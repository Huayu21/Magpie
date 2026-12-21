// Magpie slim: embedded Frayxel motion model weights (121 floats).
// Generated from Frayxel-SDK-0.7.5-D3D11 models/motion.json (MIT license).
#pragma once

namespace Magpie {

// Row-major weights for the FXRT_MODEL_2X midpoint visibility scorer:
// w(8x12) + b(12) + out(12) + bias(1). Never null; static storage.
const float* FrayxelModelWeights() noexcept;

}
// namespace Magpie
