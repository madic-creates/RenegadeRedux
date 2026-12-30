// The reactive mask as the passes read it that spare blended effects in front of a surface: a new mark on the surface
// (trace.frag: r and g alone) is none (Blended_Mask in rhi_trace_fresh.h).
float Blended_Mask(vec4 mask)
{
	return mask.g > 0.0 && mask.b <= 0.0 && mask.r <= mask.g ? 0.0 : clamp(mask.r, 0.0, 1.0);
}

// A new mark that clearly changes the pixel (New_Mark there).
bool New_Mark(vec4 mask)
{
	return mask.g > 0.25 && mask.b <= 0.0 && mask.r <= mask.g;
}
