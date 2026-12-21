#pragma once
#include <cstdint>
#include <functional>
#include <memory>

struct ID3D11Texture2D;

namespace Magpie {

class DeviceResources;

struct FrayxelFrameGenerationSettings {
	uint32_t multiplier = 2;
	uint32_t shaderVariant = 0;
	// 0 = FXRT_FLOW (pure optical flow), 1 = FXRT_MODEL_2X (embedded midpoint
	// visibility model, fixed 2x). Values follow the Frayxel_FrameGeneration
	// effect's `model` parameter; the stream is created accordingly.
	uint32_t model = 0;
};

// Experimental Frayxel Frame Generation adapter. Pure optical-flow RGB frame
// generation on the backend D3D11 device; the SDK owns its internal history,
// so no cross-device interop, guidance textures or motion vectors are needed.
class FrayxelFrameGenerator {
public:
	struct Impl;
	using PublishCallback = std::function<bool(ID3D11Texture2D*, uint64_t)>;

	FrayxelFrameGenerator();
	FrayxelFrameGenerator(const FrayxelFrameGenerator&) = delete;
	FrayxelFrameGenerator& operator=(const FrayxelFrameGenerator&) = delete;
	~FrayxelFrameGenerator();

	bool Initialize(
		DeviceResources& resources,
		ID3D11Texture2D* input,
		const FrayxelFrameGenerationSettings& settings
	) noexcept;
	bool Draw(
		ID3D11Texture2D* input,
		uint64_t frameId,
		const PublishCallback& publishGeneratedFrame
	) noexcept;
	void RequestHistoryReset() noexcept;
	void SetProfilerEnabled(bool enabled) noexcept;
	bool Drain() noexcept;

	const FrayxelFrameGenerationSettings& Settings() const noexcept {
		return _requestedSettings;
	}
	uint32_t Multiplier() const noexcept;
	float LastGpuMilliseconds() const noexcept;
	uint32_t LastGeneratedCount() const noexcept;

private:
	// 仅在 MP_ENABLE_FRAYXEL_FRAME_GENERATION 构建中使用；无 SDK 的 CI 构建里 ClangCL -Werror 会报未使用
	[[maybe_unused]] std::unique_ptr<Impl> _impl;
	[[maybe_unused]] bool _profilerEnabled = false;
	[[maybe_unused]] uint32_t _lastGeneratedCount = 0;
	FrayxelFrameGenerationSettings _requestedSettings{};
};

}
