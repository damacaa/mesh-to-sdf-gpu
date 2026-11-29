#version 460 core

layout(location = 0) out vec4 out_integratedIllum; // RGB = integrated illumination, A = variance
layout(location = 1) out vec4 out_moments;         // RG = luminance moments, B = history length, A = last raw luminance
layout(location = 2) out vec4 out_historyNormal;   // RGB = normal, A = hit mask
layout(location = 3) out vec4 out_historyWorldPos; // RGB = world position, A = signed material ID

in vec2 v_texCoord;

uniform sampler2D t_currIllum;     // RGB = raw illumination, A = linear depth
uniform sampler2D t_currNormal;    // RGB = world normal, A = hit mask
uniform sampler2D t_currWorldPos;  // RGB = world position, A = signed material ID

uniform sampler2D t_prevIllum;     // Previous temporal result and variance
uniform sampler2D t_prevMoments;   // Previous moments (1st, 2nd, history length)
uniform sampler2D t_prevNormal;    // Previous normal + hit mask
uniform sampler2D t_prevWorldPos;  // Previous world position

uniform mat4 u_prevViewProj;
uniform vec2 u_resolution;
uniform float u_alpha;             // Minimum weight for the current sample
uniform float u_maxHistory;        // Max history frames (default ~32.0)
uniform int u_resetHistory;        // 1 rejects all previous samples
uniform mat4 u_dynamicPrevFromCurr;
uniform int u_dynamicMoved;
uniform int u_rejectDynamic;
uniform int u_cameraMoved;         // 1 if camera moved this frame, 0 if static
uniform float u_historyFixFrames;  // Pixels with a shorter history get a spatial prefilter (0 = off)

float luminance(vec3 color)
{
	return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

// Check nearby samples only when a bright sample exceeds the range of its history.
float supportedLuminance(ivec2 pixel, vec4 surface, vec3 normal, float rawLum, float historyLimit)
{
	if (rawLum <= historyLimit) return rawLum;
	float brightest = 0.0;
	int count = 0;
	for (int y = -1; y <= 1; ++y)
	{
		for (int x = -1; x <= 1; ++x)
		{
			if (x == 0 && y == 0) continue;
			ivec2 tap = pixel + ivec2(x, y);
			if (any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, ivec2(u_resolution)))) continue;
			vec4 neighbor = texelFetch(t_currWorldPos, tap, 0);
			if (neighbor.w != surface.w || abs(dot(normal, neighbor.xyz - surface.xyz)) >= 0.15) continue;
			vec4 tapNormal = texelFetch(t_currNormal, tap, 0);
			if (tapNormal.a < 0.5 || dot(normal, tapNormal.xyz) <= 0.75) continue;
			float lum = luminance(texelFetch(t_currIllum, tap, 0).rgb);
			if (isnan(lum) || isinf(lum)) continue;
			brightest = max(brightest, lum);
			++count;
		}
	}
	return count >= 3 ? min(rawLum, max(historyLimit, 4.0 * brightest + 0.25)) : rawLum;
}

// Test whether nearby receivers changed brightness in the same direction.
float lightingChange(ivec2 pixel, vec4 surface, vec3 normal, float centerDelta)
{
	float sum = 0.0;
	float sumSquares = 0.0;
	float historicalVariance = 0.0;
	int count = 0;
	for (int y = -1; y <= 1; ++y)
	{
		for (int x = -1; x <= 1; ++x)
		{
			ivec2 tap = pixel + ivec2(x, y);
			if (any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, ivec2(u_resolution)))) continue;
			vec4 neighbor = texelFetch(t_currWorldPos, tap, 0);
			if (neighbor.w != surface.w || abs(dot(normal, neighbor.xyz - surface.xyz)) >= 0.15) continue;
			vec3 tapNormal = texelFetch(t_currNormal, tap, 0).xyz;
			if (dot(normal, tapNormal) <= 0.75) continue;

			ivec2 prevTap = tap;
			if (u_cameraMoved != 0)
			{
				vec4 clip = u_prevViewProj * vec4(neighbor.xyz, 1.0);
				if (clip.w <= 1e-5) continue;
				prevTap = ivec2(floor((0.5 * clip.xy / clip.w + 0.5) * u_resolution));
				if (any(lessThan(prevTap, ivec2(0))) || any(greaterThanEqual(prevTap, ivec2(u_resolution)))) continue;
			}
			vec4 previous = texelFetch(t_prevWorldPos, prevTap, 0);
			if (previous.w != neighbor.w || abs(dot(tapNormal, previous.xyz - neighbor.xyz)) >= 0.15) continue;
			if (dot(tapNormal, texelFetch(t_prevNormal, prevTap, 0).xyz) <= 0.75) continue;
			vec4 stats = texelFetch(t_prevMoments, prevTap, 0);
			float lum = luminance(texelFetch(t_currIllum, tap, 0).rgb);
			if (stats.b < 4.0 || any(isnan(stats)) || any(isinf(stats)) || isnan(lum) || isinf(lum)) continue;
			// Express each change relative to the brightness of its own receiver.
			float scale = max(stats.x, 0.1);
			float delta = (lum - stats.x) / scale;
			sum += delta;
			sumSquares += delta * delta;
			historicalVariance += max(stats.y - stats.x * stats.x, 0.0) / (scale * scale);
			++count;
		}
	}
	if (count < 4 || sum * centerDelta <= 0.0) return 0.0;
	float mean = sum / float(count);
	float variance = max(sumSquares / float(count) - mean * mean, historicalVariance / float(count));
	float error = max(sqrt(variance / float(count)), 0.04);
	return smoothstep(1.75, 3.0, abs(mean) / error);
}

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	vec3 currIllum = texelFetch(t_currIllum, pixel, 0).rgb;
	if (any(isnan(currIllum)) || any(isinf(currIllum)))
	{
		currIllum = vec3(0.0);
	}
	vec4 currNormalSample = texelFetch(t_currNormal, pixel, 0);
	vec3 currNormal = currNormalSample.rgb;
	float currHit = currNormalSample.a;
	vec4 surface = texelFetch(t_currWorldPos, pixel, 0);
	vec3 currWorldPos = surface.xyz;
	bool dynamicSurface = surface.w < 0.0;
	bool dynamicMoved = dynamicSurface && (u_dynamicMoved != 0);
	vec3 prevWorldPos = dynamicMoved ? (u_dynamicPrevFromCurr * vec4(currWorldPos, 1.0)).xyz : currWorldPos;
	vec3 prevCheckNormal = dynamicMoved ? normalize(mat3(u_dynamicPrevFromCurr) * currNormal) : currNormal;
	bool reproject = u_cameraMoved != 0 || dynamicMoved;

	// Always write current geometry to history buffers for next frame
	out_historyNormal = currNormalSample;
	out_historyWorldPos = surface;

	// If background / sky hit, no temporal reprojection is performed
	if (currHit < 0.5)
	{
		float lum = luminance(currIllum);
		out_integratedIllum = vec4(currIllum, 0.0);
		out_moments = vec4(lum, lum * lum, 1.0, lum);
		return;
	}

	vec2 prevUV;
	if (!reproject)
	{
		prevUV = v_texCoord;
	}
	else
	{
		vec4 prevClip = u_prevViewProj * vec4(prevWorldPos, 1.0);
		prevUV = (prevClip.w > 1e-5) ? (prevClip.xy / prevClip.w * 0.5 + 0.5) : vec2(-1.0);
	}

	bool inside = (prevUV.x >= 0.0 && prevUV.x <= 1.0 && prevUV.y >= 0.0 && prevUV.y <= 1.0);

	// 4-tap bilateral bilinear reprojection prevents bleeding across depth/normal edges
	vec2 prevPos = prevUV * u_resolution - 0.5;
	ivec2 p0 = ivec2(floor(prevPos));
	vec2 f = clamp(fract(prevPos), 0.0, 1.0);

	float w[4];
	w[0] = (1.0 - f.x) * (1.0 - f.y);
	w[1] = f.x * (1.0 - f.y);
	w[2] = (1.0 - f.x) * f.y;
	w[3] = f.x * f.y;

	ivec2 offsets[4] = ivec2[4](
		ivec2(0, 0),
		ivec2(1, 0),
		ivec2(0, 1),
		ivec2(1, 1)
	);

	vec3 prevIllumSum = vec3(0.0);
	vec4 prevStatsSum = vec4(0.0);
	float weightSum = 0.0;

	for (int i = 0; i < (reproject ? 4 : 1) && inside && u_resetHistory == 0 && !(dynamicSurface && u_rejectDynamic != 0); ++i)
	{
		ivec2 tapCoord = !reproject ? ivec2(gl_FragCoord.xy) : (p0 + offsets[i]);
		if (tapCoord.x < 0 || tapCoord.x >= int(u_resolution.x) ||
		    tapCoord.y < 0 || tapCoord.y >= int(u_resolution.y))
		{
			continue;
		}

		vec4 tapNormalSample = texelFetch(t_prevNormal, tapCoord, 0);
		if (tapNormalSample.a < 0.5)
		{
			continue;
		}

		vec3 tapNormal = tapNormalSample.rgb;
		vec4 previousSurface = texelFetch(t_prevWorldPos, tapCoord, 0);
		if (previousSurface.w != surface.w) continue;
		vec3 tapPos = previousSurface.xyz;

		// Bilateral rejection: discard taps belonging to different geometry (e.g. foreground emissive object)
		bool tapNormalValid = dot(prevCheckNormal, tapNormal) > 0.75;
		float tapPlaneDist = abs(dot(prevCheckNormal, prevWorldPos - tapPos));
		bool tapDepthValid = (tapPlaneDist < 0.15);

		if (tapNormalValid && tapDepthValid)
		{
			float tapW = !reproject ? 1.0 : w[i];
			vec4 tapIllum = texelFetch(t_prevIllum, tapCoord, 0);
			vec4 tapMoments = texelFetch(t_prevMoments, tapCoord, 0);

			if (!any(isnan(tapIllum)) && !any(isinf(tapIllum)) &&
			    !any(isnan(tapMoments)) && !any(isinf(tapMoments)) && tapMoments.b >= 1.0)
			{
				prevIllumSum += tapIllum.rgb * tapW;
				prevStatsSum += tapMoments * tapW;
				weightSum += tapW;
			}
		}
	}

	bool historyValid = (weightSum > 1e-4);

	float rawLum = luminance(currIllum);

	vec3 integratedIllum;
	vec2 integratedMoments;
	float historyLength;

	if (historyValid)
	{
		vec3 prevIllum = prevIllumSum / weightSum;
		vec4 stats = prevStatsSum / weightSum;
		float shadowChange = 0.0;
		float sigma = sqrt(max(stats.y - stats.x * stats.x, 0.0));
		float delta = rawLum - stats.x;
		if (!dynamicSurface && stats.b >= 4.0 && (u_dynamicMoved != 0 || u_rejectDynamic != 0)
			&& abs(delta) > max(0.1 * stats.x, 0.02))
			shadowChange = lightingChange(pixel, surface, currNormal, delta);
		// A repeated highlight or a bright neighborhood can support a real change in lighting.
		float historyLimit = max(max(6.0 * stats.x + 0.25, stats.x + 6.0 * sigma), 1.5 * stats.a);
		float lum = mix(supportedLuminance(pixel, surface, currNormal, rawLum, historyLimit), rawLum, shadowChange);
		if (lum < rawLum) currIllum *= lum / rawLum;

		historyLength = min(stats.b + 1.0, u_maxHistory);
		if (shadowChange > 0.0) historyLength = min(historyLength, 1.0 / (0.75 * shadowChange));
		float alpha = max(u_alpha, 1.0 / historyLength);

		// Accumulate the same input signal in the color and the moments.
		integratedIllum = mix(prevIllum, currIllum, alpha);
		integratedMoments = mix(stats.rg, vec2(lum, lum * lum), alpha);
	}
	else
	{
		historyLength = 1.0;
		integratedIllum = currIllum;
		integratedMoments = vec2(rawLum, rawLum * rawLum);
	}

	float spatialVariance = 0.0;
	bool historyFix = historyLength < u_historyFixFrames;
	if (historyLength < 4.0 || historyFix)
	{
		// Estimate luminance variance from nearby geometry while history is short.
		vec3 spatialColor = vec3(0.0);
		vec2 spatialMoments = vec2(0.0);
		float spatialWeight = 0.0;
		float peak = 0.0, second = 0.0;
		vec3 peakColor = vec3(0.0);
		float peakWeight = 0.0;
		for (int dy = -3; dy <= 3; ++dy)
		{
			for (int dx = -3; dx <= 3; ++dx)
			{
				ivec2 tap = pixel + ivec2(dx, dy);
				if (any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, ivec2(u_resolution)))) continue;
				vec4 normal = texelFetch(t_currNormal, tap, 0);
				if (normal.a < 0.5) continue;
				vec4 neighbor = texelFetch(t_currWorldPos, tap, 0);
				if (neighbor.w != surface.w) continue;
				vec3 color = texelFetch(t_currIllum, tap, 0).rgb;
				if (any(isnan(color)) || any(isinf(color))) continue;
				float planeDist = abs(dot(currNormal, currWorldPos - neighbor.xyz));
				float weight = pow(max(dot(currNormal, normal.xyz), 0.0), 32.0);
				weight *= exp(-planeDist / 0.15 - float(dx * dx + dy * dy) / 8.0);
				if (weight < 0.001) continue;
				float lum = luminance(color);
				if (lum > peak)
				{
					second = peak;
					peak = lum;
					peakColor = color;
					peakWeight = weight;
				}
				else second = max(second, lum);
				spatialColor += color * weight;
				spatialMoments += vec2(lum, lum * lum) * weight;
				spatialWeight += weight;
			}
		}
		if (spatialWeight > 1e-5)
		{
			// Limit a single bright tap before it spreads to newly visible pixels.
			float limit = 3.0 * second + 0.1;
			if (peak > limit && spatialWeight - peakWeight >= 2.0)
			{
				spatialColor -= peakColor * (1.0 - limit / peak) * peakWeight;
				spatialMoments -= vec2(peak - limit, peak * peak - limit * limit) * peakWeight;
			}
			spatialColor /= spatialWeight;
			spatialMoments /= spatialWeight;
			if (historyLength < 4.0)
			{
				spatialVariance = max(0.0, spatialMoments.y - spatialMoments.x * spatialMoments.x);
			}
			if (historyFix)
			{
				// Start from the spatial average and move to the temporal result as history grows.
				float t = clamp((historyLength - 1.0) / max(u_historyFixFrames - 1.0, 1.0), 0.0, 1.0);
				integratedIllum = mix(spatialColor, integratedIllum, t);
				integratedMoments = mix(spatialMoments, integratedMoments, t);
			}
		}
	}

	if (any(isnan(integratedIllum)) || any(isinf(integratedIllum)))
	{
		integratedIllum = currIllum;
	}
	// Convert the per-sample variance into the variance of the accumulated mean.
	float variance = max(spatialVariance, integratedMoments.y - integratedMoments.x * integratedMoments.x);
	float effAlpha = historyValid ? max(u_alpha, 1.0 / historyLength) : 1.0;
	variance *= effAlpha / (2.0 - effAlpha);

	if (isnan(variance) || isinf(variance) || variance < 0.0)
	{
		variance = 0.0;
	}

	out_integratedIllum = vec4(integratedIllum, variance);
	out_moments = vec4(integratedMoments, historyLength, rawLum);
}
