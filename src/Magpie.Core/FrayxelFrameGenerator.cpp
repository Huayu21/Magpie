#include "pch.h"
#include "FrayxelFrameGenerator.h"
#include "FrayxelModelWeights.h"
#include "DeviceResources.h"
#include "Logger.h"

#ifdef MP_ENABLE_FRAYXEL_FRAME_GENERATION
#include <frayxel.h>
#include <frayxel_rt.h>
#include <frayxel_rt_d3d11.h>

namespace Magpie {

struct FrayxelFrameGenerator::Impl {
	// First member: destroyed last, so the API table stays valid while the
	// destructor releases the stream.
	wil::unique_hmodule module;
	FxRtApi11 api{};
	FxRtStream11* stream = nullptr;
	ID3D11Device* device = nullptr;
	ID3D11DeviceContext* context = nullptr;
	uint32_t multiplier = 2;
	std::vector<winrt::com_ptr<ID3D11Texture2D>> outputTextures;
	std::vector<winrt::com_ptr<ID3D11UnorderedAccessView>> outputViews;
	winrt::com_ptr<ID3D11ShaderResourceView> inputView;
	ID3D11Texture2D* inputTexture = nullptr;
	bool resetPending = false;

	~Impl() {
		if (stream && api.destroy) {
			api.destroy(stream);
		}
	}
};

FrayxelFrameGenerator::FrayxelFrameGenerator() = default;
FrayxelFrameGenerator::~FrayxelFrameGenerator() = default;

bool FrayxelFrameGenerator::Initialize(
	DeviceResources& resources,
	ID3D11Texture2D* input,
	const FrayxelFrameGenerationSettings& settings
) noexcept {
	_impl = std::make_unique<Impl>();
	_requestedSettings = settings;

	auto& impl = *_impl;
	impl.device = resources.GetD3DDevice();
	impl.context = resources.GetD3DDC();
	if (!impl.device || !impl.context || !input) {
		Logger::Get().Error("FrayxelFG initialization missing device/context/input");
		return false;
	}

	// 1. Locate the runtime DLL next to the executable.
	wchar_t modulePath[MAX_PATH]{};
	if (!GetModuleFileNameW(nullptr, modulePath, MAX_PATH)) {
		Logger::Get().Win32Error("GetModuleFileNameW failed while locating frayxel_gpu.dll");
		return false;
	}
	const std::filesystem::path dllPath =
		std::filesystem::path(modulePath).parent_path() / L"frayxel_gpu.dll";
	impl.module.reset(LoadLibraryW(dllPath.c_str()));
	if (!impl.module) {
		Logger::Get().Win32Error(fmt::format("LoadLibraryW({}) failed", dllPath.string()));
		return false;
	}
	const auto getApi = reinterpret_cast<FxRtGetApi11Fn>(
		GetProcAddress(impl.module.get(), "fxGetRealtimeApiD3D11"));
	if (!getApi) {
		Logger::Get().Error("fxGetRealtimeApiD3D11 export is missing from frayxel_gpu.dll");
		return false;
	}

	// 2. Resolve the D3D11 realtime API table (V2 ABI).
	impl.api = {};
	impl.api.structSize = sizeof(FxRtApi11);
	const int32_t apiStatus = getApi(FXRT_ABI_V2, &impl.api);
	if (apiStatus != FXRT_OK || impl.api.abiVersion != FXRT_ABI_V2) {
		Logger::Get().Error(fmt::format(
			"Frayxel realtime API mismatch: status={} abi={:#x}", apiStatus, impl.api.abiVersion));
		return false;
	}

	// 3. Validate device capabilities.
	FxRtCaps11 caps{};
	caps.structSize = sizeof(FxRtCaps11);
	if (impl.api.getCaps(impl.device, &caps) != FXRT_OK) {
		Logger::Get().Error(fmt::format("Frayxel getCaps failed: {}",
			impl.api.lastError ? (impl.api.lastError() ? impl.api.lastError() : "n/a") : "n/a"));
		return false;
	}
	if (!(caps.flags & FXRT_CAP_FLOW)) {
		Logger::Get().Error("Frayxel SDK reports no pure-flow capability");
		return false;
	}

	// 4. Create the stream with the encoding that matches the input texture.
	D3D11_TEXTURE2D_DESC desc{};
	input->GetDesc(&desc);
	if (desc.Width < 32 || desc.Height < 32) {
		Logger::Get().Error(fmt::format("FrayxelFG input below 32px minimum: {}x{}",
			desc.Width, desc.Height));
		return false;
	}
	FxRtConfig11 config{};
	config.structSize = sizeof(FxRtConfig11);
	const bool useModel = settings.model == 1 && (caps.flags & FXRT_CAP_MODEL_2X);
	if (useModel) {
		// Embedded midpoint visibility model (frayxel-dis-midpoint-v1). Fixed
		// 2x; the SDK ignores the multiplier but honours outputMask slot 0.
		config.algorithm = FXRT_MODEL_2X;
		config.weights = FrayxelModelWeights();
		config.weightCount = 121;
		impl.multiplier = 2;
	} else {
		if (settings.model == 1) {
			Logger::Get().Warn("Frayxel model capability missing; falling back to pure flow");
		}
		config.algorithm = FXRT_FLOW;
	}
	config.shaderVariant = settings.shaderVariant == 1 ? FXRT_PERFORMANCE : FXRT_STANDARD;
	switch (desc.Format) {
	case DXGI_FORMAT_R8G8B8A8_UNORM:
		// SDR, FX_COLOR_SDR is the default encoding.
		break;
	case DXGI_FORMAT_R16G16B16A16_FLOAT:
		if (!(caps.flags & FXRT_CAP_SCRGB)) {
			Logger::Get().Error("Frayxel SDK lacks scRGB support for HDR input");
			return false;
		}
		config.options = FXRT_SCRGB;
		break;
	default:
		Logger::Get().Error(fmt::format(
			"FrayxelFG unsupported input format {}", (uint32_t)desc.Format));
		return false;
	}
	if (impl.api.create(impl.device, &config, &impl.stream) != FXRT_OK) {
		Logger::Get().Error(fmt::format("Frayxel stream creation failed: {}",
			impl.api.lastError ? (impl.api.lastError() ? impl.api.lastError() : "n/a") : "n/a"));
		return false;
	}

	// 5. Verify that the runtime accepts this DXGI format as input and output.
	uint32_t formatFlags = 0;
	if (impl.api.queryFormat(impl.stream, (uint32_t)desc.Format, &formatFlags) != FXRT_OK ||
		!(formatFlags & FX_FORMAT_INPUT) || !(formatFlags & FX_FORMAT_OUTPUT)) {
		Logger::Get().Error(fmt::format(
			"Frayxel queryFormat rejected format {} (flags={:#x})",
			(uint32_t)desc.Format, formatFlags));
		return false;
	}

	// 6. Clamp the multiplier against the SDK capability and allocate the
	//    generated-frame texture pool. All views are same-device D3D11, so
	//    submit dispatches and publication CopyResource calls execute in
	//    order on the immediate context; each texture is safe to reuse once
	//    the previous publication has been queued.
	if (!useModel) {
		// Flow path: honour the user multiplier, clamped against the SDK
		// capability. The model path keeps its fixed 2x.
		impl.multiplier = std::clamp(settings.multiplier, 2u,
			std::min(caps.maxFlowMultiplier ? caps.maxFlowMultiplier : FX_MAX_FLOW_MULTIPLIER,
				(uint32_t)FX_MAX_FLOW_MULTIPLIER));
	}
	const uint32_t outputCount = impl.multiplier - 1;
	impl.outputTextures.resize(outputCount);
	impl.outputViews.resize(outputCount);
	for (uint32_t i = 0; i < outputCount; ++i) {
		const CD3D11_TEXTURE2D_DESC td(desc.Format, desc.Width, desc.Height,
			1, 1, D3D11_BIND_UNORDERED_ACCESS);
		HRESULT hr = impl.device->CreateTexture2D(&td, nullptr, impl.outputTextures[i].put());
		if (FAILED(hr)) {
			Logger::Get().ComError("FrayxelFG output texture creation failed", hr);
			return false;
		}
		hr = impl.device->CreateUnorderedAccessView(
			impl.outputTextures[i].get(), nullptr, impl.outputViews[i].put());
		if (FAILED(hr)) {
			Logger::Get().ComError("FrayxelFG output UAV creation failed", hr);
			return false;
		}
	}

	// 7. Input view for the first submission.
	HRESULT hr = impl.device->CreateShaderResourceView(input, nullptr, impl.inputView.put());
	if (FAILED(hr)) {
		Logger::Get().ComError("FrayxelFG input SRV creation failed", hr);
		return false;
	}
	impl.inputTexture = input;

	Logger::Get().Info(fmt::format(
		"FrayxelFG stream ready: {}x{} format={} variant={} algorithm={} multiplier={}x",
		desc.Width, desc.Height, (uint32_t)desc.Format,
		settings.shaderVariant == 1 ? "performance" : "standard",
		useModel ? "model-2x" : "flow", impl.multiplier));
	return true;
}

bool FrayxelFrameGenerator::Draw(
	ID3D11Texture2D* input,
	uint64_t frameId,
	const PublishCallback& publishGeneratedFrame
) noexcept {
	if (!_impl || !_impl->stream || !input || !publishGeneratedFrame) {
		return false;
	}
	auto& impl = *_impl;
	if (impl.inputTexture != input) {
		// The pipeline rebuilt its output texture (resize or resource
		// generation change); recreate the view for the new texture.
		impl.inputView = nullptr;
		HRESULT hr = impl.device->CreateShaderResourceView(input, nullptr, impl.inputView.put());
		if (FAILED(hr)) {
			Logger::Get().ComError("FrayxelFG input SRV recreation failed", hr);
			return false;
		}
		impl.inputTexture = input;
	}

	FxRtInput11 inputDesc{};
	inputDesc.structSize = sizeof(FxRtInput11);
	inputDesc.flags = impl.resetPending ? FXRT_RESET_BEFORE : 0u;
	inputDesc.multiplier = impl.multiplier;
	inputDesc.outputMask = impl.multiplier >= 2 ? (1u << (impl.multiplier - 1)) - 1u : 0u;
	inputDesc.frameId = frameId;
	inputDesc.timestampNs = 0;
	inputDesc.current = impl.inputView.get();
	for (uint32_t i = 0; i < impl.outputViews.size(); ++i) {
		inputDesc.outputs[i] = impl.outputViews[i].get();
	}

	FxRtResult11 result{};
	result.structSize = sizeof(FxRtResult11);
	const int32_t status = impl.api.submit(impl.stream, &inputDesc, &result);
	impl.resetPending = false;
	if (status < 0) {
		Logger::Get().Error(fmt::format("Frayxel submit failed: status={} detail={}",
			status, impl.api.lastError && impl.api.lastError() ? impl.api.lastError() : "n/a"));
		return false;
	}

	// WARMUP (1), HISTORY_ONLY (2) and NOT_READY (3) simply publish no
	// generated frame this round; the SDK snapshots history internally.
	uint32_t published = 0;
	for (uint32_t i = 0; i < impl.outputTextures.size(); ++i) {
		if (result.validMask & (1u << i)) {
			if (!publishGeneratedFrame(impl.outputTextures[i].get(), 0)) {
				Logger::Get().Warn("FrayxelFG generated-frame publication failed");
				return false;
			}
			++published;
		}
	}
	_lastGeneratedCount = published;
	return true;
}

void FrayxelFrameGenerator::RequestHistoryReset() noexcept {
	if (_impl) {
		_impl->resetPending = true;
	}
}

void FrayxelFrameGenerator::SetProfilerEnabled(bool enabled) noexcept {
	_profilerEnabled = enabled;
}

bool FrayxelFrameGenerator::Drain() noexcept {
	// All SDK work and publications run on the immediate context; a flush is
	// enough to retire queued dispatches before teardown.
	if (_impl && _impl->context) {
		_impl->context->Flush();
	}
	return true;
}

uint32_t FrayxelFrameGenerator::Multiplier() const noexcept {
	return _impl ? _impl->multiplier : _requestedSettings.multiplier;
}

float FrayxelFrameGenerator::LastGpuMilliseconds() const noexcept {
	return 0.0f;
}

uint32_t FrayxelFrameGenerator::LastGeneratedCount() const noexcept {
	return _lastGeneratedCount;
}

}

#else

namespace Magpie {

struct FrayxelFrameGenerator::Impl {};
FrayxelFrameGenerator::FrayxelFrameGenerator() = default;
FrayxelFrameGenerator::~FrayxelFrameGenerator() = default;
bool FrayxelFrameGenerator::Initialize(
	DeviceResources&, ID3D11Texture2D*,
	const FrayxelFrameGenerationSettings&) noexcept {
	Logger::Get().Error("Frayxel Frame Generation is disabled at build time");
	return false;
}
bool FrayxelFrameGenerator::Draw(
	ID3D11Texture2D*, uint64_t, const PublishCallback&) noexcept {
	return false;
}
void FrayxelFrameGenerator::RequestHistoryReset() noexcept {}
void FrayxelFrameGenerator::SetProfilerEnabled(bool enabled) noexcept { _profilerEnabled = enabled; }
bool FrayxelFrameGenerator::Drain() noexcept { return true; }
uint32_t FrayxelFrameGenerator::Multiplier() const noexcept {
	return _requestedSettings.multiplier;
}
float FrayxelFrameGenerator::LastGpuMilliseconds() const noexcept { return 0.0f; }
uint32_t FrayxelFrameGenerator::LastGeneratedCount() const noexcept { return 0; }

}

#endif
