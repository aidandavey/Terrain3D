R"(
#version 450

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0, std430) restrict readonly buffer InputHeights {
	float heights[];
} input_heights;

layout(set = 0, binding = 1, std430) restrict writeonly buffer OutputHeights {
	float heights[];
} output_heights;

layout(set = 0, binding = 2, std430) restrict readonly buffer Parameters {
	float width;
	float height;
	float amplitude;
	float frequency;
	float seed;
} parameters;

float hash(vec2 p) {
	return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float noise(vec2 p) {
	vec2 i = floor(p);
	vec2 f = fract(p);

	vec2 u = f * f * (3.0 - 2.0 * f);

	return mix(
		mix(hash(i), hash(i + vec2(1.0, 0.0)), u.x),
		mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), u.x),
		u.y
	);
}

float fbm(vec2 p) {
	float value = 0.0;
	float amplitude = 0.5;

	for (int i = 0; i < 4; i++) {
		value += amplitude * noise(p);
		p *= 2.0;
		amplitude *= 0.5;
	}

	return value;
}

void main() {
	uint x = gl_GlobalInvocationID.x;
	uint y = gl_GlobalInvocationID.y;

	uint width = uint(parameters.width);
	uint height = uint(parameters.height);

	if (x >= width || y >= height) {
		return;
	}

	uint index = y * width + x;

	vec2 position = vec2(x, y) * parameters.frequency;
	position += vec2(parameters.seed);

	float generated_height = fbm(position);

	// Centre noise approximately around zero.
	generated_height = (generated_height - 0.5) * 2.0;

	output_heights.heights[index] =
		input_heights.heights[index] +
		generated_height * parameters.amplitude;
}
)"