// Copyright © 2023-2026 Cory Petkovsek, Roope Palmroos, and Contributors.

#include "terrain_3d.h"
#include "terrain_3d_compute.h"
#include "tests.h"

using namespace Terrain3DTests;

namespace {
bool compare_arrays(const PackedFloat32Array &a, const PackedFloat32Array &b) {
	if (a.size() != b.size()) {
		return false;
	}
	for (int i = 0; i < a.size(); i++) {
		if (a[i] * 2.f != b[i]) {
			return false;
		}
	}
	return true;
}

void _on_buffer_data_received(const PackedFloat32Array &p_data) {
	UtilityFunctions::print("Buffer data received:");
	UtilityFunctions::print(p_data);
	UtilityFunctions::print("");
}
} // namespace

void test_heightmap_compute(Terrain3D *p_terrain) {
	Terrain3D *terrain = create_test_terrain(p_terrain, 64, 1.f);
	Terrain3DCompute *compute = memnew(Terrain3DCompute);
	// false = local device, true = global device (rendering thread, async only)
	bool use_global_device = true;
	EXPECT_TRUE(compute->initialize(terrain->get_compute_manager(), "compute_heightmap", use_global_device));

	// Set the data size to match the heightmap size (may be 2D/3D, but in this case it's 2D)
	// This could use a better name, but it is used to calculate the dispatch size based on the local size of the compute shader.
	// It describes the size of the data being processed by the compute shader, which in this case is a heightmap of size 64x64.
	compute->set_data_size(Vector3i(64, 64, 1));

	PackedFloat32Array input_heights;
	input_heights.resize(64 * 64);
	input_heights.fill(0.f);
	PackedFloat32Array parameters = {
		64.f,
		64.f,
		30.f,
		0.005f,
		42.f
	};
	compute->connect_callback("output_heights", callable_mp_static(&_on_buffer_data_received));

	compute->set_uniform_array("parameters", parameters);
	compute->set_uniform_array("input_heights", input_heights);

	compute->allocate_storage_buffer("output_heights", 64 * 64);
	//compute->set_uniform("output_heights", input_heights);
	compute->queue_dispatch();
	// Now we have queued one compute job, we need to dispatch it to the GPU for processing.
	terrain->get_compute_manager()->dispatch_queued();
	// Try to read back the output buffer from the compute immediately shader. This will block until the compute shader has finished executing.
	// For the global device, this will not work as the compute shader runs on the rendering thread asynchronously, so we will get an empty array.
	//PackedFloat32Array output = compute->get_storage_buffer_array("output_heights");
	//UtilityFunctions::print("Heightmap Input array :", input_heights);
	//UtilityFunctions::print("Heightmap Output array :", output);
	free_test_terrain(terrain);
}

void test_compute(Terrain3D *p_terrain) {
	// New approach
	Terrain3D *terrain = create_test_terrain(p_terrain, 64, 1.f);
	Terrain3DCompute *compute = memnew(Terrain3DCompute);

	// Once on initialize, the compute shader will be compiled and ready to use. The compute shader can be used multiple times with different input data.
	bool use_global_device = false;
	compute->initialize(terrain->get_compute_manager(), "compute_example", use_global_device);

	// The local size is the number of threads per workgroup, and the data size is the total number of threads to be dispatched.
	compute->set_local_size(Vector3i(2, 1, 1));
	compute->set_data_size(Vector3i(5, 1, 1));

	// Add the buffers which will be operated on by the compute shader. The buffer name must match the name used in the compute shader code. The buffer type can be UNIFORM_BUFFER, STORAGE_BUFFER, or TEXTURE_BUFFER.
	// The last two parameters are the set, and binding.
	//
	// It is better to use multiple sets for different types of data, as this allows us to update only the sets which have changed, and not all of them.
	// Recommend a we use:

	//		Set 0 for large input data which changes infrequently between calls - like an input heightmap/control/map (write/read only on load/save)
	//		Set 1 for input data which changes more frequently - like brush settings or parameters

	// Push constants are sent with the dispatch call and do not require a buffer to be allocated, but they are limited in size and cannot be read back from the GPU.
	// Push constants are faster to update, but limited to 128 bytes, so we can use them for small data which changes frequently between calls, like brush position or other small parameters.

	// Binding is simply the key within the set.

	// Sets and their bindings do not need to be sequential, but it is recommended to use sequential bindings for simplicity and clarity.

	compute->add_uniform("my_data_buffer", RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER, Variant::FLOAT, 0, 0);
	compute->buffer_add_parameter("my_data_buffer", "data", PackedFloat32Array());

	// Connect a callback to receive the output data from the compute shader. This will be called when the compute shader has finished executing and the output buffer is ready to be read back.
	compute->connect_callback("my_data_buffer", callable_mp_static(&_on_buffer_data_received));

	compute->add_push_constant("brush_position", Vector3(0.f, 0.f, 0.f));

	// Write the compute shader code. This is a simple example that doubles the values in the input buffer and writes them to the output buffer.
	compute->_set_main_code(R"(
		// Compute shader code
		// This is a simple example that doubles the values in the input buffer and writes them to the output buffer.
		void main() {
			uint index = gl_GlobalInvocationID.x + gl_GlobalInvocationID.y * 8;
			my_data_buffer.data[index] = pc.brush_position.x;
		}
	)");

	compute->build();

	// Now we can set the input data and dispatch the compute shader. The output will be written to the output buffer, which we can read back after the compute shader has finished executing.
	PackedFloat32Array input;
	input.resize(10);
	input.fill(0.f);

	for (int i = 0; i < 5; ++i) {
		compute->set_uniform_array("my_data_buffer", input);
		compute->set_push_constant("brush_position", Vector3(static_cast<float>(i * 3), 2.f, 3.f));
		compute->queue_dispatch();
		terrain->get_compute_manager()->dispatch_queued();
		terrain->get_compute_manager()->sync_compute();
	}

	// Read back the output buffer from the compute shader. This will block until the compute shader has finished executing.
	// It will be needed in cases like saving the output to a file or using it in the CPU for further processing (reading back a region after a compute shader has operated on it).
	PackedFloat32Array output = compute->get_storage_buffer_array("my_data_buffer");

	// Don't forget to destroy - we have GPU resources allocated, so we need to free them when we are done with the compute shader.
	compute->destroy();
	//memdelete(compute);

	free_test_terrain(terrain);
	return;
}
