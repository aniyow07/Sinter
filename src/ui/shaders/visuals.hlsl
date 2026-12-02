// Sinter background visuals: one full-screen triangle, drawn before the ImGui panels.
// Compiled at build time by dxc (cmake/Shaders.cmake) into DXIL, embedded in sinter_ui.
// SDL GPU resource layout (D3D12): fragment uniform buffers are register(bN, space3).
//
// VSMain and PSMain are compiled separately (-E). Params must match ui::VisualParams.

struct VSOut {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;  // 0,0 top left .. 1,1 bottom right
};

VSOut VSMain(uint id : SV_VertexID)
{
    // One triangle covering the screen: (0,0) (2,0) (0,2) in uv.
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.position = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

cbuffer Params : register(b0, space3)
{
    float2 resolution;
    float time;
    float beatPulse;   // 1 on every beat, falling over the beat
    float barPulse;    // the same, on Beat 1 only
    float beatPhase;   // 0..1 through the beat
    float playing;
    float bandCount;
    float4 bands[8];    // x centre, half width (0..1 of the window), level 0..1, on
    float4 colours[8];  // RGB
};

float4 PSMain(VSOut i) : SV_Target0
{
    const float2 uv = i.uv;
    const float aspect = resolution.x / max(resolution.y, 1.0);
    const float up = 1.0 - uv.y;  // 0 at the bottom

    // Base: dark, a slow drift so a still screen is not dead.
    float3 colour = lerp(float3(0.035, 0.035, 0.05), float3(0.07, 0.06, 0.10), up);
    colour += 0.012 * sin(time * 0.3 + uv.x * 3.0 + uv.y * 2.0);
    // Idle: a slow breathing glow low on the screen, so it is clear the visuals are on.
    const float breathe = 0.5 + 0.5 * sin(time * 0.8);
    colour += float3(0.10, 0.12, 0.25) * (1.0 - playing) * (0.4 + 0.6 * breathe) * exp(-pow((up - 0.15) / 0.18, 2.0))
              * (0.6 + 0.4 * sin(uv.x * 5.0 + time * 0.25));

    // One glow band per slot, rising from the bottom with its level.
    [unroll] for (int b = 0; b < 8; ++b) {
        const float4 band = bands[b];
        if (band.w < 0.5) continue;
        const float dx = (uv.x - band.x) / max(band.y, 1e-4);
        const float across = exp(-dx * dx * 1.5);
        const float top = band.z * 0.8;
        const float fill = smoothstep(top + 0.04, top - 0.04, up) * (0.25 + 0.75 * up / max(top, 0.05));
        const float edge = exp(-pow((up - top) / 0.012, 2.0)) * step(0.01, band.z);
        colour += colours[b].rgb * across * (0.35 * fill + 0.6 * edge) * (1.0 + 0.6 * beatPulse);
    }

    // Beat flash from the centre; Beat 1 adds a ring that grows over the beat.
    const float2 d = (uv - 0.5) * float2(aspect, 1.0);
    const float r = length(d);
    colour += float3(0.35, 0.45, 0.7) * beatPulse * exp(-r * r * 5.0) * 0.45 * playing;
    const float ringR = 0.08 + beatPhase * 0.9;
    const float ringFade = step(1e-4, barPulse) * (1.0 - beatPhase) * (1.0 - beatPhase);
    colour += float3(1.0, 0.5, 0.2) * (ringFade * exp(-pow((r - ringR) / 0.025, 2.0)) * 0.8 + barPulse * exp(-r * r * 3.0) * 0.25);

    // Vignette keeps the panels readable at the edges.
    colour *= 1.0 - 0.45 * saturate(r * 0.9);
    return float4(colour, 1.0);
}
