#! arcsyntax-test grammar="HLSL" marker="//"
#include "Common.hlsli"
// <- meta.preprocessor.include.hlsl
//       ^^^^^^^^^^^^^^ string.quoted.other.include.hlsl
#pragma region Lighting
// <- meta.preprocessor.hlsl
cbuffer PerFrame : register(b0)
// <- storage.type.hlsl
//                 ^^^^^^^^ keyword.other.hlsl
{
    float4x4 viewProj;
//  ^^^^^^^^ storage.type.vector.hlsl
    float3 sunDir; /* block
//                 ^^^^^^^^ comment.block.hlsl
      comment */ uint count;
// <- comment.block.hlsl
//          ^^ comment.block.hlsl
//               ^^^^ storage.type.hlsl
};
Texture2D<float4> albedo : register(t0);
// <- storage.type.hlsl
//        ^^^^^^ storage.type.vector.hlsl
SamplerState linearClamp;
// <- storage.type.hlsl
[numthreads(8, 8, 1)]
//^^^^^^^^^ meta.attribute.hlsl
//          ^ constant.numeric.hlsl
float4 PSMain(in float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
//     ^^^^^^ entity.name.function.hlsl
//            ^^ storage.modifier.hlsl
//                            ^^^^^^^^^^^ support.variable.semantic.hlsl
//                                                    ^^^^^^^^^^ support.variable.semantic.hlsl
{
    float3 n = normalize(cross(sunDir, float3(0.0, 1.0f, .5h)));
//             ^^^^^^^^^ support.function.hlsl
//                       ^^^^^ support.function.hlsl
//                                     ^^^^^^ storage.type.vector.hlsl
//                                            ^^^ constant.numeric.hlsl
//                                                 ^^^^ constant.numeric.hlsl
//                                                       ^^^ constant.numeric.hlsl
    if (n.y > 0.5) discard; // done
//  ^^ keyword.control.hlsl
//          ^ keyword.operator.hlsl
//                 ^^^^^^^ keyword.control.hlsl
//                          ^^^^^^^ comment.line.double-slash.hlsl
    return albedo.Sample(linearClamp, uv) * 0x10u;
//  ^^^^^^ keyword.control.hlsl
//                ^^^^^^ support.function.hlsl
//                                          ^^^^^ constant.numeric.hlsl
}
#pragma endregion
// <- meta.preprocessor.hlsl
