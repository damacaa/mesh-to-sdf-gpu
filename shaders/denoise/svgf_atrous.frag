#version 460 core

layout(location = 0) out vec4 out_filtered; // RGB = filtered illumination, A = filtered variance

uniform sampler2D t_illumination; // RGB = illumination, A = variance
uniform sampler2D t_normal;       // RGB = world normal, A = hit mask
uniform sampler2D t_worldPos;     // RGB = world position, A = signed material ID
uniform sampler2D t_albedo;       // A = minimum modulation factor
uniform int u_demodulateAlbedo;

uniform int u_stepSize;           // 1, 2, 4, 8, ...
uniform vec2 u_resolution;
uniform float u_phiNormal;        // Normal sensitivity (default ~32.0)
uniform float u_phiDepth;         // Depth sensitivity (default ~1.0)
uniform float u_phiLuminance;     // Luminance/variance sensitivity (default ~4.0)

uniform sampler2D t_moments;      // B = temporal history length
uniform float u_alpha;            // Temporal blend weight of settled pixels
uniform float u_maxRadiusScale;   // Max radius multiplier for short history (<= 1 = off)

const float kernelWeights[5] = float[5](0.0625, 0.25, 0.375, 0.25, 0.0625);

float luminance(vec3 color)
{
	return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

vec2 localGuide(ivec2 pixel, vec4 surface, vec3 normal, float centerLum, float centerVariance)
{
	// Use the local mean as a guide where noise explains the luminance differences.
	const float gaussian[3] = float[3](0.25, 0.5, 0.25);
	vec3 sum = vec3(0.0);
	float weightSum = 0.0;
	for (int y = -1; y <= 1; ++y)
	{
		for (int x = -1; x <= 1; ++x)
		{
			ivec2 tap = pixel + ivec2(x, y);
			if (any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, ivec2(u_resolution)))) continue;
			vec4 neighbor = texelFetch(t_worldPos, tap, 0);
			if (neighbor.w != surface.w || abs(dot(normal, neighbor.xyz - surface.xyz)) > u_phiDepth) continue;
			vec4 tapNormal = texelFetch(t_normal, tap, 0);
			if (tapNormal.a < 0.5 || dot(normal, tapNormal.xyz) <= 0.75) continue;
			vec4 sampleValue = texelFetch(t_illumination, tap, 0);
			if (any(isnan(sampleValue)) || any(isinf(sampleValue)) || sampleValue.a < 0.0) continue;
			float lum = luminance(sampleValue.rgb);
			float weight = gaussian[x + 1] * gaussian[y + 1];
			sum += vec3(lum, lum * lum, sampleValue.a) * weight;
			weightSum += weight;
		}
	}
	if (weightSum <= 0.0) return vec2(centerLum, centerVariance);
	vec3 means = sum / weightSum;
	float spread = max(means.y - means.x * means.x, 0.0);
	float noiseFraction = clamp(min(centerVariance, means.z) / max(spread, 1e-8), 0.0, 1.0);
	return vec2(mix(centerLum, means.x, noiseFraction), means.z);
}

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	vec4 centerIllumVar = texelFetch(t_illumination, pixel, 0);
	vec3 centerColor = centerIllumVar.rgb;
	float centerVariance = centerIllumVar.a;

	if (any(isnan(centerColor)) || any(isinf(centerColor)))
	{
		centerColor = vec3(0.0);
	}
	if (isnan(centerVariance) || isinf(centerVariance) || centerVariance < 0.0)
	{
		centerVariance = 0.0;
	}

	vec4 centerNormalSample = texelFetch(t_normal, pixel, 0);
	vec3 centerNormal = centerNormalSample.rgb;
	float centerHit = centerNormalSample.a;

	// Pass sky / miss pixels straight through without filtering
	if (centerHit < 0.5)
	{
		out_filtered = vec4(centerColor, centerVariance);
		return;
	}

	vec4 surface = texelFetch(t_worldPos, pixel, 0);
	float centerLum = luminance(centerColor);
	vec2 guide = localGuide(pixel, surface, centerNormal, centerLum, centerVariance);
	vec4 albedo = texelFetch(t_albedo, pixel, 0);
	vec3 modulation = max(albedo.rgb, vec3(albedo.a));
	// Tighten the luminance test as the distance between taps increases.
	float lumScale = u_phiLuminance * inversesqrt(float(u_stepSize));

	// Pixels with a short history have fewer samples. Widen their kernel so that
	// they average about as many samples as a settled pixel.
	int stepSize = u_stepSize;
	if (u_stepSize > 1 && u_maxRadiusScale > 1.0)
	{
		float history = max(texelFetch(t_moments, pixel, 0).b, 1.0);
		float settledAlpha = clamp(u_alpha, 1e-3, 1.0);
		float pixelAlpha = max(settledAlpha, 1.0 / history);
		float settledSamples = (2.0 - settledAlpha) / settledAlpha;
		float pixelSamples = (2.0 - pixelAlpha) / pixelAlpha;
		float radiusScale = clamp(sqrt(settledSamples / pixelSamples), 1.0, u_maxRadiusScale);
		stepSize = max(1, int(round(float(u_stepSize) * radiusScale)));
	}

	vec3 sumColor = vec3(0.0);
	float sumVariance = 0.0;
	float sumWeight = 0.0;

	for (int dy = -2; dy <= 2; ++dy)
	{
		for (int dx = -2; dx <= 2; ++dx)
		{
			ivec2 tap = pixel + ivec2(dx, dy) * stepSize;
			if (any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, ivec2(u_resolution)))) continue;
			vec4 neighbor = texelFetch(t_worldPos, tap, 0);
			if (neighbor.w != surface.w) continue;

			vec4 tapNormalSample = texelFetch(t_normal, tap, 0);
			float tapHit = tapNormalSample.a;
			if (tapHit < 0.5)
			{
				continue;
			}

			vec3 tapNormal = tapNormalSample.rgb;
			vec4 tapIllumVar = texelFetch(t_illumination, tap, 0);
			vec3 tapColor = tapIllumVar.rgb;
			float tapVariance = tapIllumVar.a;

			if (any(isnan(tapColor)) || any(isinf(tapColor)))
			{
				continue;
			}
			if (isnan(tapVariance) || isinf(tapVariance) || tapVariance < 0.0)
			{
				tapVariance = 0.0;
			}

			float tapLum = luminance(tapColor);

			// Edge-stopping weights
			float dotN = clamp(dot(centerNormal, tapNormal), 0.0, 1.0);
			float wNormal = pow(dotN, u_phiNormal);

			float planeDist = abs(dot(centerNormal, surface.xyz - neighbor.xyz));
			float wDepth = exp(-min(planeDist / max(u_phiDepth, 1e-3), 20.0));

			// Compare the difference with the noise at both ends of the tap.
			float noise = sqrt(guide.y + tapVariance);
			float lumDenom = max(lumScale * noise, 1e-5);
			float lumDifference = max(abs(guide.x - tapLum) - 0.5 * noise, 0.0) / lumDenom;
			float wLum = exp(-lumDifference * lumDifference);

			float wSpatial = kernelWeights[dx + 2] * kernelWeights[dy + 2];
			float w = wSpatial * wNormal * wDepth * wLum;
			if (u_demodulateAlbedo != 0)
			{
				// Dark texels can amplify specular noise when the tracer divides by albedo.
				vec4 tapAlbedo = texelFetch(t_albedo, tap, 0);
				vec3 tapModulation = max(tapAlbedo.rgb, vec3(tapAlbedo.a));
				vec3 ratio = min(modulation, tapModulation) / max(modulation, tapModulation);
				w *= min(ratio.r, min(ratio.g, ratio.b));
			}

			sumColor += tapColor * w;
			sumVariance += tapVariance * w * w;
			sumWeight += w;
		}
	}

	if (sumWeight <= 1e-5 || isnan(sumWeight))
	{
		out_filtered = vec4(centerColor, centerVariance);
		return;
	}

	vec3 filteredColor = sumColor / sumWeight;
	float filteredVariance = sumVariance / (sumWeight * sumWeight);

	if (any(isnan(filteredColor)) || any(isinf(filteredColor)))
	{
		filteredColor = centerColor;
	}
	if (isnan(filteredVariance) || isinf(filteredVariance))
	{
		filteredVariance = centerVariance;
	}

	out_filtered = vec4(filteredColor, filteredVariance);
}
