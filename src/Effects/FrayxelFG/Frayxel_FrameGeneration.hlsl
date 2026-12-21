// Experimental Frayxel Frame Generation adapter. The native D3D11 SDK
// replaces this pass and inserts flow-interpolated frames before the
// captured real frame. Works on any vendor GPU (RGB-only optical flow).

//!MAGPIE EFFECT
//!VERSION 4
//!SORT_NAME Frayxel FG_Experimental

//!PARAMETER
//!LABEL Frame Multiplier
//!DEFAULT 2
//!MIN 2
//!MAX 6
//!STEP 1
int multiplier;

//!PARAMETER
//!LABEL Shader Variant
//!DEFAULT 0
//!OPTION 0 Standard
//!OPTION 1 Performance
int shaderVariant;

//!PARAMETER
//!LABEL Motion Model
//!DEFAULT 1
//!OPTION 0 Optical flow
//!OPTION 1 AI fusion (2x)
int model;

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
Texture2D OUTPUT;

//!SAMPLER
//!FILTER POINT
SamplerState sam;

//!PASS 1
//!STYLE PS
//!IN INPUT
//!OUT OUTPUT

MF4 Pass1(float2 pos) {
	return INPUT.SampleLevel(sam, pos, 0);
}
