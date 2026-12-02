// Astra Duo iPhone — affichage des écrans de jeu (quadrilatère texturé).
// GPL-3.0-or-later.
#include <metal_stdlib>
using namespace metal;

struct QuadUniforms
{
   float4 dst;   // x, y, largeur, hauteur en coordonnées normalisées (-1..1)
   float4 src;   // x, y, largeur, hauteur dans la texture (0..1)
};

struct VOut
{
   float4 position [[position]];
   float2 uv;
};

vertex VOut astra_quad_vertex(uint vid [[vertex_id]], constant QuadUniforms &u [[buffer(0)]])
{
   float2 corner = float2((vid == 1 || vid == 3) ? 1.0 : 0.0, (vid >= 2) ? 1.0 : 0.0);
   VOut out;
   out.position = float4(u.dst.x + corner.x * u.dst.z, u.dst.y - corner.y * u.dst.w, 0.0, 1.0);
   out.uv = u.src.xy + corner * u.src.zw;
   return out;
}

fragment float4 astra_quad_fragment(VOut in [[stage_in]], texture2d<float> tex [[texture(0)]],
      sampler smp [[sampler(0)]])
{
   return float4(tex.sample(smp, in.uv).rgb, 1.0);
}
