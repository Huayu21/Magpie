// Magpie.Bridge implementation. See Magpie.Bridge.h for the contract.
//
// Deliberately dependency-light: no WinRT, no exceptions across the ABI, no
// AppSettings (its Initialize path requires ResourceLoader/resources.pri,
// which the Rust-host package no longer ships). Config I/O mirrors the
// legacy reader's rules: UTF-8, root object, <= 16 MiB, crash-safe writes.
//
// Logging goes through the Shared Logger (spdlog), same as the rest of the
// code base, so bridge diagnostics land in logs\magpie.log next to the exe.
//
// The config-location rules are inlined from src/Magpie/ConfigLocations.h:
// that header lives in the WinUI project, which the bridge must not include.

#include "pch.h"
#include "Magpie.Bridge.h"

// Windows 头文件
#include <SDKDDKVer.h>
#include <windows.h>
#include <shlobj.h>

// C++ 运行时头文件
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// WIL
#define WIL_ENABLE_EXCEPTIONS
// 防止编译失败
#define RESOURCE_SUPPRESS_STL
#include <wil/stl.h>
#undef RESOURCE_SUPPRESS_STL
#undef WIL_ENABLE_EXCEPTIONS
#include <wil/resource.h>
#include <wil/win32_helpers.h>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include "CommonSharedConstants.h"
#include "Logger.h"
#include "StrHelper.h"

namespace fs = std::filesystem;

namespace {

constexpr int32_t BridgeAbiVersion = 1;
// 与 ConfigPersistence::MaxFileBytes 保持一致
constexpr size_t MaxConfigBytes = 16 * 1024 * 1024;

struct BridgeState {
	std::mutex mutex;
	bool initialized = false;
	bool initResult = false;
	fs::path configPath;
	fs::path configDir;
	bool portableMode = false;
	std::string lastError;
	// 返回给宿主的字符串由桥持有，下一次调用前有效
	std::string returned;
};

BridgeState& State() {
	static BridgeState state;
	return state;
}

const char* ReturnString(std::string value) {
	BridgeState& state = State();
	state.returned = std::move(value);
	return state.returned.empty() ? "" : state.returned.c_str();
}

// 宿主传来的 UTF-8 转宽字符；失败返回空串
std::wstring Utf8ToWide(std::string_view utf8) {
	if (utf8.empty()) return {};
	const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
		utf8.data(), (int)utf8.size(), nullptr, 0);
	if (size <= 0) return {};
	std::wstring result(size, L'\0');
	MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
		utf8.data(), (int)utf8.size(), result.data(), size);
	return result;
}

std::string WideToUtf8(const wchar_t* text, size_t length) {
	if (!text || !length) return {};
	const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
		text, (int)length, nullptr, 0, nullptr, nullptr);
	if (size <= 0) return {};
	std::string result(size, '\0');
	WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
		text, (int)length, result.data(), size, nullptr, nullptr);
	return result;
}

std::string PathToUtf8(const fs::path& path) {
	return WideToUtf8(path.c_str(), path.native().size());
}

// 与 ConfigLocations::Directory 相同的目录规则
fs::path ConfigDirectory(const fs::path& exe, const fs::path& localAppData, bool portable) {
	auto directory = portable ? exe / L"config" / L"v4e" :
		localAppData / L"Magpie" / L"config" / L"v4e";
	directory.make_preferred();
	return directory;
}

struct ConfigSelection {
	fs::path destination;
	fs::path source;
	DWORD error = ERROR_SUCCESS;
	bool portable = false;
};

// 与 ConfigLocations::Select 相同的位置选择规则
ConfigSelection SelectConfigLocation(const fs::path& exe, const fs::path& localAppData) {
	const auto portable = ConfigDirectory(exe, localAppData, true) / CommonSharedConstants::CONFIG_FILENAME;
	const auto user = ConfigDirectory(exe, localAppData, false) / CommonSharedConstants::CONFIG_FILENAME;
	ConfigSelection result;
	result.destination = user;
	const std::pair<fs::path, bool> candidates[]{
		{portable, true}, {user, false}, {user.native() + L".bak", false},
		{(exe / L"config" / L"config.json").make_preferred(), true},
		{(localAppData / L"Magpie" / L"config" / L"v4" / L"config.json").make_preferred(), false},
		{(localAppData / L"Magpie" / L"config" / L"v4" / L"config.json.bak").make_preferred(), false}
	};
	for (const auto& [path, isPortable] : candidates) {
		const DWORD attributes = GetFileAttributesW(path.c_str());
		const DWORD error = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() :
			(attributes & FILE_ATTRIBUTE_DIRECTORY) ? ERROR_DIRECTORY : ERROR_SUCCESS;
		if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) continue;
		result.source = path;
		result.portable = isPortable;
		result.destination = isPortable ? portable : user;
		result.error = error;
		break;
	}
	return result;
}

const fs::path& ExePath() noexcept {
	// 等价于 Magpie::Win32Helper::GetExePath：桥不链接 Magpie.Core 静态库，
	// 避免把 dwmapi/MinHook 等宿主依赖拖进链接（LNK2001）。
	static const fs::path exePath = [] {
		wchar_t buf[MAX_PATH];
		const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
		return fs::path(std::wstring(buf, len));
	}();
	return exePath;
}

bool CreateDirIfNotExist(const std::wstring& path) noexcept {
	// 等价于 Magpie::Win32Helper::CreateDir：逐级创建，已存在视为成功
	if (path.empty()) return false;
	std::error_code ec;
	fs::create_directories(path, ec);
	return !ec || fs::exists(path);
}

bool ResolveConfigPath() {
	BridgeState& state = State();

	wil::unique_cotaskmem_string localAppData;
	const HRESULT hr = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, localAppData.put());
	if (FAILED(hr)) {
		state.lastError = "SHGetKnownFolderPath failed";
		Logger::Get().ComError("Magpie.Bridge: SHGetKnownFolderPath failed", hr);
		return false;
	}

	const fs::path exeDirectory = ExePath().parent_path();
	const ConfigSelection selected = SelectConfigLocation(exeDirectory, fs::path(localAppData.get()));
	if (selected.error != ERROR_SUCCESS && selected.error != ERROR_FILE_NOT_FOUND
		&& selected.error != ERROR_PATH_NOT_FOUND) {
		// 可读性问题不阻塞桥：目标路径仍然有效，宿主界面上会显示状态
		Logger::Get().Win32Error("Magpie.Bridge: 检查配置位置时出现问题");
	}

	state.configPath = selected.destination;
	state.configDir = state.configPath.parent_path();
	state.portableMode = selected.portable;

	// 确保配置文件夹存在
	if (!CreateDirIfNotExist(state.configDir.native())) {
		const DWORD error = GetLastError();
		state.lastError = "Create config directory failed: " + std::to_string(error);
		Logger::Get().Win32Error("Magpie.Bridge: 创建配置文件夹失败");
		return false;
	}
	return true;
}

bool ReadFileUtf8(const fs::path& path, std::string& content) noexcept {
	try {
		std::ifstream file(path, std::ios::binary);
		if (!file.good()) return false;
		content.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
		return content.size() <= MaxConfigBytes;
	} catch (...) {
		return false;
	}
}

// 去掉 UTF-8 BOM
std::string_view StripBom(std::string_view text) noexcept {
	if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
	return text;
}

bool ParseConfigObject(std::string_view text) noexcept {
	if (text.empty()) return false;
	rapidjson::Document doc;
	doc.Parse<rapidjson::kParseValidateEncodingFlag>(text.data(), text.size());
	return !doc.HasParseError() && doc.IsObject();
}

bool WriteFileUtf8(const fs::path& path, std::string_view content) noexcept {
	try {
		std::ofstream file(path, std::ios::binary | std::ios::trunc);
		if (!file.good()) return false;
		file.write(content.data(), (std::streamsize)content.size());
		file.flush();
		return file.good();
	} catch (...) {
		return false;
	}
}

bool ReplaceFileAtomic(const fs::path& target, const fs::path& staging) noexcept {
	// MoveFileExW + MOVEFILE_REPLACE_EXISTING：同卷 rename，崩溃安全
	if (!MoveFileExW(staging.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
		Logger::Get().Win32Error("Magpie.Bridge: 替换配置文件失败");
		DeleteFileW(staging.c_str());
		return false;
	}
	return true;
}

bool JsonEscapeTo(std::string& out, std::string_view text) {
	// 非 ASCII 字符（路径可能含中文）直接透传，JSON 支持 UTF-8
	for (const char c : text) {
		switch (c) {
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if ((unsigned char)c < 0x20) {
				char buf[7];
				snprintf(buf, sizeof(buf), "\\u%04x", (unsigned char)c);
				out += buf;
			} else {
				out += c;
			}
		}
	}
	return true;
}

// ---------------------------------------------------------------------------
// Effect catalog snapshot (slim modules + purpose interfaces)
// ---------------------------------------------------------------------------

HMODULE BridgeModule() noexcept {
	static const int anchor = 0;
	HMODULE module = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&anchor), &module);
	return module;
}

std::pair<const char*, DWORD> LoadCatalogResource(const wchar_t* name) noexcept {
	const HMODULE module = BridgeModule();
	if (!module) return { nullptr, 0 };
	const HRSRC resource = FindResourceW(module, name, RT_RCDATA);
	if (!resource) return { nullptr, 0 };
	const DWORD size = SizeofResource(module, resource);
	const HGLOBAL loaded = LoadResource(module, resource);
	const char* bytes = loaded ? static_cast<const char*>(LockResource(loaded)) : nullptr;
	if (!bytes || !size) return { nullptr, 0 };
	return { bytes, size };
}

std::string ResolveCatalogLanguage(const char* language) {
	if (language) {
		std::string lower;
		for (const char* p = language; *p; ++p) {
			const char c = *p;
			lower += (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
		}
		if (lower.starts_with("zh")) return "zh-Hans";
		if (lower.starts_with("en")) return "en-US";
	}
	const LANGID langId = GetUserDefaultUILanguage();
	return PRIMARYLANGID(langId) == LANG_CHINESE ? "zh-Hans" : "en-US";
}

// 扫描 <exe>/effects/**/*.hlsl，返回形如 "NvidiaVFX\VFG" 的效果 ID 列表（已排序去重）
std::vector<std::string> ScanInstalledEffects(const fs::path& directory) {
	std::vector<std::string> ids;
	std::error_code ec;
	if (!fs::is_directory(directory, ec)) return ids;
	try {
		for (const auto& entry : fs::recursive_directory_iterator(
				directory, fs::directory_options::skip_permission_denied)) {
			std::error_code fileEc;
			if (!entry.is_regular_file(fileEc) || fileEc) continue;
			if (entry.path().extension() != L".hlsl") continue;
			std::error_code relEc;
			const fs::path rel = fs::relative(entry.path(), directory, relEc);
			if (relEc) continue;
			const std::wstring relWide = rel.generic_wstring();
			std::string id = WideToUtf8(relWide.c_str(), relWide.size());
			if (id.size() <= 5) continue;
			id.resize(id.size() - 5);
			for (char& c : id) if (c == '/') c = '\\';
			ids.push_back(std::move(id));
		}
	} catch (...) {
	}
	std::sort(ids.begin(), ids.end());
	ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
	return ids;
}

std::string_view JsonString(const rapidjson::Value& obj, const char* key) {
	if (!obj.IsObject()) return {};
	const auto it = obj.FindMember(key);
	if (it == obj.MemberEnd() || !it->value.IsString()) return {};
	return { it->value.GetString(), it->value.GetStringLength() };
}

void AddJsonString(rapidjson::Value& obj, const char* key, std::string_view value,
	rapidjson::Document::AllocatorType& alloc) {
	rapidjson::Value k(key, alloc);
	rapidjson::Value v;
	if (value.empty()) {
		v.SetString("", 0, alloc);
	} else {
		v.SetString(value.data(), (rapidjson::SizeType)value.size(), alloc);
	}
	obj.AddMember(k, v, alloc);
}

rapidjson::Value BuildSubcategories(const rapidjson::Value& category,
	rapidjson::Document::AllocatorType& alloc) {
	rapidjson::Value subs(rapidjson::kArrayType);
	const auto it = category.FindMember("subcategories");
	if (it == category.MemberEnd() || !it->value.IsArray()) return subs;
	for (const auto& sub : it->value.GetArray()) {
		if (!sub.IsObject()) continue;
		rapidjson::Value item(rapidjson::kObjectType);
		AddJsonString(item, "name", JsonString(sub, "name"), alloc);
		AddJsonString(item, "description", JsonString(sub, "description"), alloc);
		subs.PushBack(item, alloc);
	}
	return subs;
}

std::string BuildEffectsJson(const char* language) {
	const std::string lang = ResolveCatalogLanguage(language);
	const auto [bytes, size] = LoadCatalogResource(
		lang == "zh-Hans" ? L"EFFECT_CATALOG_ZH_HANS" : L"EFFECT_CATALOG_EN_US");
	if (!bytes) return {};

	std::string_view text(bytes, size);
	if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
	rapidjson::Document catalog;
	catalog.Parse<rapidjson::kParseValidateEncodingFlag>(text.data(), text.size());
	if (catalog.HasParseError() || !catalog.IsObject()) return {};

	const auto categoriesIt = catalog.FindMember("categories");
	const auto effectsIt = catalog.FindMember("effects");
	if (categoriesIt == catalog.MemberEnd() || !categoriesIt->value.IsArray() ||
		effectsIt == catalog.MemberEnd() || !effectsIt->value.IsArray()) {
		return {};
	}

	const fs::path effectsDir = ExePath().parent_path() / L"effects";
	const std::vector<std::string> installed = ScanInstalledEffects(effectsDir);
	auto isInstalled = [&](std::string_view id) {
		return std::binary_search(installed.begin(), installed.end(), std::string(id));
	};
	auto isInterfaceCategory = [](std::string_view id) {
		return id == "antialiasing" || id == "sharpen";
	};
	auto isModuleCategory = [](std::string_view id) {
		return id == "frame" || id == "upscale";
	};

	rapidjson::Document out(rapidjson::kObjectType);
	auto& alloc = out.GetAllocator();
	out.AddMember("abiVersion", BridgeAbiVersion, alloc);
	AddJsonString(out, "language", lang, alloc);
	AddJsonString(out, "effectsDirectory", PathToUtf8(effectsDir), alloc);
	out.AddMember("installedCount", (rapidjson::SizeType)installed.size(), alloc);

	rapidjson::Value categories(rapidjson::kArrayType);
	rapidjson::Value modules(rapidjson::kArrayType);
	rapidjson::Value interfaces(rapidjson::kArrayType);
	for (const auto& category : categoriesIt->value.GetArray()) {
		if (!category.IsObject()) continue;
		const std::string_view id = JsonString(category, "id");
		if (id.empty()) continue;
		const std::string_view name = JsonString(category, "name");
		const std::string_view description = JsonString(category, "description");
		const bool isInterface = isInterfaceCategory(id);

		// 已安装计数：目录中该分类下实际存在 hlsl 的效果数
		rapidjson::SizeType categoryInstalled = 0;
		for (const auto& effect : effectsIt->value.GetArray()) {
			if (JsonString(effect, "category") == id && isInstalled(JsonString(effect, "id"))) {
				++categoryInstalled;
			}
		}

		rapidjson::Value cat(rapidjson::kObjectType);
		AddJsonString(cat, "id", id, alloc);
		AddJsonString(cat, "name", name, alloc);
		AddJsonString(cat, "description", description, alloc);
		cat.AddMember("interface", isInterface, alloc);
		cat.AddMember("installedCount", categoryInstalled, alloc);
		rapidjson::Value subcategories = BuildSubcategories(category, alloc);
		cat.AddMember("subcategories", subcategories, alloc);
		categories.PushBack(cat, alloc);

		if (isModuleCategory(id)) {
			rapidjson::Value module(rapidjson::kObjectType);
			AddJsonString(module, "id", id, alloc);
			AddJsonString(module, "name", name, alloc);
			AddJsonString(module, "description", description, alloc);
			rapidjson::Value moduleEffects(rapidjson::kArrayType);
			for (const auto& effect : effectsIt->value.GetArray()) {
				if (!effect.IsObject() || JsonString(effect, "category") != id) continue;
				const std::string_view effectId = JsonString(effect, "id");
				if (effectId.empty()) continue;
				rapidjson::Value item(rapidjson::kObjectType);
				AddJsonString(item, "id", effectId, alloc);
				AddJsonString(item, "name", JsonString(effect, "name"), alloc);
				AddJsonString(item, "summary", JsonString(effect, "summary"), alloc);
				AddJsonString(item, "details", JsonString(effect, "details"), alloc);
				AddJsonString(item, "level", JsonString(effect, "level"), alloc);
				AddJsonString(item, "recommendation", JsonString(effect, "recommendation"), alloc);
				rapidjson::Value purposes(rapidjson::kArrayType);
				const auto purposesIt = effect.FindMember("purposes");
				if (purposesIt != effect.MemberEnd() && purposesIt->value.IsArray()) {
					for (const auto& purpose : purposesIt->value.GetArray()) {
						if (purpose.IsString()) {
							rapidjson::Value value;
							value.SetString(purpose.GetString(), purpose.GetStringLength(), alloc);
							purposes.PushBack(value, alloc);
						}
					}
				}
				item.AddMember("purposes", purposes, alloc);
				const bool nvidiaRtx = effectId.starts_with("DLSS") ||
					effectId.starts_with("NvidiaVFX\\") || effectId.starts_with("RTXVideo\\");
				item.AddMember("nvidiaRtx", nvidiaRtx, alloc);
				item.AddMember("installed", isInstalled(effectId), alloc);
				moduleEffects.PushBack(item, alloc);
			}
			module.AddMember("effects", moduleEffects, alloc);
			modules.PushBack(module, alloc);
		} else if (isInterface) {
			rapidjson::Value iface(rapidjson::kObjectType);
			AddJsonString(iface, "id", id, alloc);
			AddJsonString(iface, "name", name, alloc);
			AddJsonString(iface, "description", description, alloc);
			rapidjson::Value purposes(rapidjson::kArrayType);
			rapidjson::Value purpose;
			purpose.SetString(id.data(), (rapidjson::SizeType)id.size(), alloc);
			purposes.PushBack(purpose, alloc);
			iface.AddMember("purposes", purposes, alloc);
			rapidjson::Value subcategories = BuildSubcategories(category, alloc);
			iface.AddMember("subcategories", subcategories, alloc);
			interfaces.PushBack(iface, alloc);
		}
	}
	out.AddMember("categories", categories, alloc);
	out.AddMember("modules", modules, alloc);
	out.AddMember("interfaces", interfaces, alloc);

	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	out.Accept(writer);
	return std::string(buffer.GetString(), buffer.GetSize());
}

}
// namespace

BRIDGE_API int32_t magpie_bridge_abi_version(void) {
	return BridgeAbiVersion;
}

BRIDGE_API bool magpie_bridge_initialize(void) {
	BridgeState& state = State();
	std::lock_guard lock(state.mutex);
	if (state.initialized) return state.initResult;
	state.initialized = true;

	Logger& logger = Logger::Get();
	// 桥可能先于宿主初始化日志：重复初始化无害（spdlog rotating_logger_mt 会替换）
	logger.Initialize(spdlog::level::info, CommonSharedConstants::LOG_PATH,
		CommonSharedConstants::LOG_MAX_SIZE, 1);
	logger.Info("Magpie.Bridge: 初始化");

	if (!ResolveConfigPath()) {
		state.initResult = false;
		return false;
	}

	logger.Info(StrHelper::Concat("Magpie.Bridge: 配置文件 ", PathToUtf8(state.configPath),
		state.portableMode ? " (便携模式)" : ""));
	state.lastError.clear();
	state.initResult = true;
	return true;
}

BRIDGE_API void magpie_bridge_free_string(const char* s) {
	UNREFERENCED_PARAMETER(s);
	BridgeState& state = State();
	std::lock_guard lock(state.mutex);
	state.returned.clear();
	state.returned.shrink_to_fit();
}

BRIDGE_API const char* magpie_bridge_config_path(void) {
	BridgeState& state = State();
	std::lock_guard lock(state.mutex);
	if (!state.initialized) return nullptr;
	return ReturnString(PathToUtf8(state.configPath));
}

BRIDGE_API const char* magpie_bridge_read_config(void) {
	BridgeState& state = State();
	std::lock_guard lock(state.mutex);
	if (!state.initialized) return nullptr;
	std::string content;
	if (!ReadFileUtf8(state.configPath, content)) return nullptr;
	return ReturnString(std::string(StripBom(content)));
}

BRIDGE_API bool magpie_bridge_validate_config(const char* json) {
	if (!json) return false;
	return ParseConfigObject(StripBom(json));
}

BRIDGE_API bool magpie_bridge_write_config(const char* json) {
	BridgeState& state = State();
	std::lock_guard lock(state.mutex);
	if (!state.initialized || !json) return false;
	const std::string_view text = StripBom(json);
	if (text.empty() || text.size() > MaxConfigBytes || !ParseConfigObject(text)) return false;

	// 统一以换行结尾（与既有配置格式一致）
	std::string normalized(text);
	normalized.push_back('\n');

	const fs::path staging = state.configPath.native() + L".tmp";
	if (!WriteFileUtf8(staging, normalized)) {
		state.lastError = "Write staging file failed";
		Logger::Get().Error("Magpie.Bridge: 写入临时配置文件失败");
		return false;
	}
	if (!ReplaceFileAtomic(state.configPath, staging)) {
		state.lastError = "Replace config file failed";
		return false;
	}
	state.lastError.clear();
	Logger::Get().Info(StrHelper::Concat("Magpie.Bridge: 配置已保存, ",
		PathToUtf8(state.configPath), ", ", std::to_string(normalized.size()), " 字节"));
	return true;
}

BRIDGE_API const char* magpie_bridge_status_json(void) {
	BridgeState& state = State();
	std::lock_guard lock(state.mutex);
	if (!state.initialized) return nullptr;

	std::string content;
	const bool exists = ReadFileUtf8(state.configPath, content);
	const bool valid = exists && ParseConfigObject(StripBom(content));

	std::string json;
	json.reserve(1024);
	json += "{\"abiVersion\":";
	json += std::to_string(BridgeAbiVersion);
	json += ",\"configPath\":\"";
	JsonEscapeTo(json, PathToUtf8(state.configPath));
	json += "\",\"configExists\":";
	json += exists ? "true" : "false";
	json += ",\"configBytes\":";
	json += std::to_string(content.size());
	json += ",\"configValid\":";
	json += valid ? "true" : "false";
	json += ",\"portableMode\":";
	json += state.portableMode ? "true" : "false";
	json += ",\"logPath\":\"";
	json += "logs/magpie.log";
	json += "\",\"effectsInstalled\":";
	json += std::to_string(ScanInstalledEffects(ExePath().parent_path() / L"effects").size());
	json += "}";
	return ReturnString(std::move(json));
}

BRIDGE_API const char* magpie_bridge_effects_json(const char* language) {
	BridgeState& state = State();
	std::lock_guard lock(state.mutex);
	if (!state.initialized) return nullptr;
	std::string json = BuildEffectsJson(language);
	if (json.empty()) return nullptr;
	return ReturnString(std::move(json));
}
