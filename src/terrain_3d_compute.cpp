// Copyright © 2023-2026 Cory Petkovsek, Roope Palmroos, and Contributors.

#include "terrain_3d_compute.h"
#include "logger.h"
#include "terrain_3d_compute_manager.h"

///////////////////////////
// Private Functions
///////////////////////////

bool Terrain3DCompute::_destroy() {
	_shader_info.destroy();
	_compute_manager = nullptr;
	set_state(InitState::DESTROYED);
	return true;
}

bool Terrain3DCompute::_create_compute_pipeline() {
	if (!is_building()) {
		LOG(ERROR, "Not in building state");
		return false;
	}
	if (_shader_info.pipeline.is_valid()) {
		LOG(ERROR, "Compute pipeline already created");
		return false;
	}
	if (!_shader_info.get_rendering_device()) {
		LOG(ERROR, "Rendering device is not valid");
		return false;
	}
	if (!_shader_info.shader.is_valid()) {
		LOG(ERROR, "Shader is not valid");
		return false;
	}
	if (!_compute_manager) {
		LOG(ERROR, "Compute manager is not valid");
		return false;
	}
	LOG(INFO, "Creating compute pipeline");
	GPUResourceInfo pipeline = _compute_manager->create_compute_pipeline(_shader_info.get_rendering_device(), _shader_info.shader);

	if (!pipeline.is_valid()) {
		LOG(ERROR, "Failed to create compute pipeline");
		return false;
	}
	_shader_info.pipeline = pipeline;
	return true;
}

void Terrain3DCompute::_free_resource(GPUResourceInfo &p_resource) {
	if (_compute_manager) {
		_compute_manager->free_resource(p_resource);
	}
}

bool Terrain3DCompute::_set_storage_buffer_array(const StringName &p_buffer_name, const uint32_t p_size, const uint32_t p_offset, const PackedFloat32Array &p_data) {
	if (!_compute_manager) {
		LOG(ERROR, "Compute manager is not valid");
		return false;
	}
	if (!_shader_info.has_buffer(p_buffer_name)) {
		LOG(ERROR, "_uniform_set does not exist for: ", p_buffer_name);
		return false;
	}
	if (!_shader_info.get_rendering_device()) {
		LOG(ERROR, "rd invalid");
		return false;
	}

	ComputeBufferInfo *original_buffer = _shader_info.get_buffer(p_buffer_name);
	if (!original_buffer) {
		LOG(ERROR, "Could not retrieve original buffer");
		return false;
	}

	const StringName uniform_name = original_buffer->name;
	const uint32_t uniform_set_index = original_buffer->set;
	const uint32_t uniform_binding = original_buffer->binding;

	const uint32_t required_size = p_offset + static_cast<uint32_t>(p_data.size());

	const uint32_t target_size = p_size > 0 ? p_size : required_size;
	if (target_size < required_size) {
		LOG(ERROR, "Target buffer size is too small for offset and data");
		return false;
	}

	const uint32_t data_size = static_cast<uint32_t>(p_data.size());
	if (original_buffer->is_valid() && !p_data.is_empty() && p_offset <= original_buffer->size &&
			data_size <= original_buffer->size - p_offset) {
		Error err = _compute_manager->buffer_update(_shader_info.get_rendering_device(),
				*original_buffer, p_offset, data_size, p_data);

		if (err != OK) {
			LOG(ERROR, "Failed to update storage buffer: ", err);
			return false;
		}
		return true;
	}

	ComputeBufferInfo new_buffer = _compute_manager->storage_buffer_create(_shader_info.get_rendering_device(), target_size, p_data);
	if (!new_buffer.is_valid()) {
		LOG(ERROR, "Failed to create storage buffer");
		return false;
	}

	ComputeUniformSetInfo *uniform_set = _shader_info.get_uniform_set(uniform_set_index);
	if (!uniform_set) {
		LOG(ERROR, "Uniform set not found: ", uniform_set_index);
		return false;
	}
	if (!uniform_set->buffers.has(uniform_binding)) {
		LOG(ERROR, "Uniform binding not found: ", uniform_binding);
		return false;
	}

	ComputeBufferInfo &uniform_buffer = uniform_set->buffers[uniform_binding];

	if (uniform_set->is_valid()) {
		_free_resource(*uniform_set);
	}

	if (uniform_buffer.is_valid()) {
		GPUResourceInfo old_buffer_resource(uniform_buffer.get_rendering_device(), uniform_buffer.get_rid(), uniform_buffer.get_name());
		_free_resource(old_buffer_resource);
	}

	uniform_buffer.set_gpu_resource(new_buffer.get_rendering_device(), new_buffer.get_rid(), uniform_name);
	uniform_buffer.size = target_size;
	_shader_info.set_buffer(uniform_name, uniform_buffer);

	return true;
}

bool Terrain3DCompute::_allocate_storage_buffer(const StringName &p_name, const uint32_t p_size) {
	if (!_shader_info.buffers.has(p_name)) {
		LOG(ERROR, "Unknown compute uniform: ", p_name);
		return false;
	}
	if (p_size == 0) {
		LOG(ERROR, "Storage buffer size cannot be zero: ", p_name);
		return false;
	}
	return _set_storage_buffer_array(p_name, p_size);
}

bool Terrain3DCompute::_allocate_storage() {
	// for each buffer, allocate storage if it is not already allocated
	for (const KeyValue<StringName, ComputeBufferInfo *> &entry : _shader_info.buffers) {
		const StringName &buffer_name = entry.key;
		if (!_allocate_storage_buffer(buffer_name, 8)) {
			LOG(ERROR, "Failed to allocate storage for buffer: ", buffer_name);
			return false;
		}
	}
	return true;
}

bool Terrain3DCompute::_add_uniform(const ComputeBufferInfo &p_info) {
	if (!is_defining()) {
		LOG(ERROR, "Cannot add uniform when not in defining state");
		return false;
	}
	if (p_info.uniform_type == RenderingDevice::UniformType::UNIFORM_TYPE_MAX) {
		LOG(ERROR, "Unknown uniform type: ", p_info.name);
		return false;
	}
	if (p_info.name.is_empty()) {
		LOG(ERROR, "Uniform name cannot be empty");
		return false;
	}
	if (p_info.set < 0) {
		LOG(ERROR, "Uniform set cannot be negative: ", p_info.name);
		return false;
	}
	if (p_info.binding < 0) {
		LOG(ERROR, "Uniform binding cannot be negative: ", p_info.name);
		return false;
	}
	if (_shader_info.has_buffer(p_info.name)) {
		LOG(ERROR, "Duplicate uniform name: ", p_info.name);
		return false;
	}
	return _shader_info.add_buffer(p_info) == OK;
}

bool Terrain3DCompute::_compile_shader() {
	const String shader_code = _shader_info.get_source_code();
	LOG(INFO, "Creating compute pipeline from shader code: \n\n" + shader_code + "\n\n");
	if (!is_building()) {
		LOG(ERROR, "State is not valid");
		return false;
	}
	if (!_compute_manager) {
		LOG(ERROR, "Compute manager is not valid");
		return false;
	}
	if (!_shader_info.get_rendering_device()) {
		LOG(ERROR, "Rendering device is not valid");
		return false;
	}

	const Ref<RDShaderSPIRV> shader_spirv = _compute_manager->shader_compile_spirv_from_source(_shader_info.get_rendering_device(), shader_code);
	if (!shader_spirv.is_valid()) {
		LOG(ERROR, "Failed to compile shader to SPIR-V: \n" + shader_code);
		return false;
	}

	const String error = shader_spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_COMPUTE);
	if (!error.is_empty()) {
		LOG(ERROR, "Compute shader compilation failed: ", error);
		LOG(MESG, shader_code)
		return false;
	}

	const GPUResourceInfo &shader = _compute_manager->shader_create_from_spirv(_shader_info.get_rendering_device(), shader_spirv);
	if (!shader.is_valid()) {
		LOG(ERROR, "Failed to create shader from source:\n " + shader_code);
		return false;
	}
	_shader_info.shader = shader;
	return true;
}

bool Terrain3DCompute::_update_uniform_sets() {
	bool success = true;
	for (const KeyValue<int, ComputeUniformSetInfo> &entry : _shader_info.uniform_sets) {
		if (entry.value.is_valid()) {
			continue;
		}
		if (!_create_uniform_set(entry.value)) {
			success = false;
		}
	}
	return success;
}

bool Terrain3DCompute::_create_uniform_set(const ComputeUniformSetInfo &p_set) {
	if (!_shader_info.get_rendering_device()) {
		LOG(ERROR, "Rendering device is not valid");
		return false;
	}
	if (!_shader_info.shader.is_valid()) {
		LOG(ERROR, "Cannot create uniform set without a valid shader");
		return false;
	}
	LOG(MESG, "Creating uniform set ", p_set.set, " for compute shader");

	TypedArray<Ref<RDUniform>> uniforms = p_set.get_uniforms_array();

	const ComputeUniformSetInfo uniform_set = _compute_manager->uniform_set_create(_shader_info.get_rendering_device(), uniforms, _shader_info.shader, p_set.set);
	if (!uniform_set.is_valid()) {
		LOG(ERROR, "Failed to create uniform set for compute shader");
		return false;
	}
	ComputeUniformSetInfo &existing_set = _shader_info.uniform_sets[p_set.set];
	existing_set.rid = uniform_set.get_rid();
	return true;
}

bool Terrain3DCompute::set_storage_buffer_array(const StringName &p_name, const PackedFloat32Array &p_data, const uint32_t p_offset, const uint32_t p_size) {
	if (!_shader_info.has_buffer(p_name)) {
		LOG(ERROR, "Unknown compute uniform: ", p_name);
		return false;
	}

	const uint32_t target_size = (p_size > 0) ? p_size : static_cast<uint32_t>(p_data.size());
	return _set_storage_buffer_array(p_name, target_size, p_offset, p_data);
}

bool Terrain3DCompute::_set_storage_buffer_rid(const StringName &p_name, const RID &p_rid) {
	if (!_shader_info.has_buffer(p_name)) {
		LOG(ERROR, "Unknown compute uniform: ", p_name);
		return false;
	}
	if (!p_rid.is_valid()) {
		LOG(ERROR, "Invalid RID for uniform: ", p_name);
		return false;
	}
	ComputeBufferInfo *info = _shader_info.get_buffer(p_name);
	if (!info) {
		LOG(ERROR, "Failed to get buffer info for uniform: ", p_name);
		return false;
	}
	info->rid = p_rid;
	info->size = 0; // Reset size
	_shader_info.invalidate_uniform_set(info->set); // Mark uniform set as invalid to force recreation
	return true;
}

///////////////////////////
// Public Functions
///////////////////////////

bool Terrain3DCompute::build() {
	LOG(MESG, "Building for shader: ", _shader_info.name);
	if (!is_defining()) {
		LOG(ERROR, "Compute cannot be built, wrong state");
		return false;
	}
	set_state(InitState::BUILDING);

	LOG(MESG, "Building push constants");
	if (!_shader_info.push_constants.build()) {
		LOG(ERROR, "Failed to build push constants");
		return false;
	}

	LOG(MESG, "Compiling shader");
	if (!_compile_shader()) {
		LOG(ERROR, "Failed to compile shader")
		return false;
	}
	LOG(MESG, "Allocating buffers");
	if (!_allocate_storage()) {
		LOG(ERROR, "Failed to allocate storage");
		return false;
	}
	LOG(MESG, "updating uniform sets");
	if (!_update_uniform_sets()) {
		LOG(ERROR, "Failed to update uniform sets");
		return false;
	}
	LOG(MESG, "Creating pipeline");
	if (!_create_compute_pipeline()) {
		LOG(ERROR, "Failed to create compute pipeline");
		return false;
	}

	set_state(InitState::READY);
	return true;
}

// Only on main thread
bool Terrain3DCompute::initialize(Terrain3DComputeManager *p_compute_manager, const String &p_name, bool p_global_device) {
	LOG(INFO, "Initializing Compute");
	if (!is_uninitialized()) {
		LOG(ERROR, "Compute init already started");
		return false;
	}
	if (!p_compute_manager) {
		LOG(ERROR, "Compute manager is not valid");
		return false;
	}
	set_state(InitState::DEFINING);

	_compute_manager = p_compute_manager;
	_shader_info = ComputeShaderInfo(p_global_device, this);

	_shader_info.name = p_name;

	if (!_shader_info.is_global_device()) {
		LOG(MESG, "Setting compute rendering device - Local");
		_shader_info.rendering_device = _compute_manager->get_rendering_device_local();
		if (!_shader_info.rendering_device) {
			LOG(ERROR, "Local RenderingDevice unavailable");
			return false;
		}
	} else {
		LOG(MESG, "Setting compute rendering device - Global");
		_shader_info.rendering_device = _compute_manager->get_rendering_device_global();
		if (!_shader_info.get_rendering_device()) {
			LOG(ERROR, "Global RenderingDevice unavailable");
			return false;
		}
	}
	return true;
}

bool Terrain3DCompute::destroy() {
	if (is_destroying() || is_destroyed()) {
		LOG(ERROR, "Compute instance may only be destroyed once")
		return false;
	}
	set_state(InitState::DESTROYING);

	if (_shader_info.is_global_device()) {
		// Can't return the result directly, since it will be executed on the render thread.
		RS->call_on_render_thread(callable_mp(this, &Terrain3DCompute::_destroy));
	} else {
		return _destroy();
	}
	return true;
}

bool Terrain3DCompute::set_state(const InitState &p_state) {
	if (_init_state == InitState::FAILED) {
		LOG(ERROR, "Cannot change state from FAILED");
		return false;
	}
	switch (p_state) {
		case InitState::UNINITIALIZED:
			LOG(ERROR, "Cannot set state to UNINITIALIZED");
			break;
		case InitState::DEFINING:
			if (_init_state != InitState::UNINITIALIZED) {
				LOG(ERROR, "Cannot set state to DEFINING from state: ", get_state_string(_init_state));
				return false;
			}
			break;
		case InitState::BUILDING:
			if (_init_state != InitState::DEFINING) {
				LOG(ERROR, "Cannot set state to BUILDING from state: ", get_state_string(_init_state));
				return false;
			}
			break;
		case InitState::READY:
			if (_init_state != InitState::BUILDING) {
				LOG(ERROR, "Cannot set state to READY from state: ", get_state_string(_init_state));
				return false;
			}
			break;
		case InitState::DESTROYING:
			if (_init_state == InitState::DESTROYED) {
				LOG(ERROR, "Cannot set state to DESTROYING from state: ", get_state_string(_init_state));
				return false;
			}
			break;
		case InitState::DESTROYED:
			if (_init_state != InitState::DESTROYING) {
				LOG(ERROR, "Cannot set state to DESTROYED from state: ", get_state_string(_init_state));
				return false;
			}
			break;
		case InitState::FAILED:
			LOG(ERROR, "Compute instance failed");
			break;
		default:
			break;
	}
	_init_state = p_state;
	LOG(MESG, "State changed to: ", get_state_string(_init_state));
	return true;
}

bool Terrain3DCompute::set_local_size(const Vector3i &p_local_size) {
	if (p_local_size.x <= 0 || p_local_size.y <= 0 || p_local_size.z <= 0) {
		return false;
	}
	_shader_info.local_size = p_local_size;
	return true;
}

bool Terrain3DCompute::set_data_size(const Vector3i &p_size) {
	if (p_size.x <= 0 || p_size.y <= 0 || p_size.z <= 0) {
		LOG(ERROR, "Invalid compute data size: ", p_size);
		return false;
	}
	_shader_info.data_size = p_size;
	return true;
}

bool Terrain3DCompute::add_uniform(const StringName &p_name, const RenderingDevice::UniformType &p_uniform_type, const Variant::Type &p_variant_type, const uint32_t &p_set, const uint32_t &p_binding) {
	ComputeBufferInfo uniform_info;
	uniform_info.name = p_name;
	uniform_info.uniform_type = p_uniform_type;
	uniform_info.variant_type = p_variant_type;
	uniform_info.set = p_set;
	uniform_info.binding = p_binding;
	return _add_uniform(uniform_info);
}

bool Terrain3DCompute::buffer_add_parameter(const StringName &p_buffer_name, const StringName &p_param_name, const Variant &p_value) {
	if (!_shader_info.has_buffer(p_buffer_name)) {
		LOG(ERROR, "Unknown compute uniform: ", p_buffer_name);
		return false;
	}
	ComputeBufferInfo *buffer_info = _shader_info.get_buffer(p_buffer_name);
	if (!buffer_info) {
		LOG(ERROR, "Failed to get buffer info for: ", p_buffer_name);
		return false;
	}
	return buffer_info->set_data(p_param_name, p_value);
}

// These functions do the same thing, but one is for defining state and the other is for ready state. This allows you to set push constants before the shader is built and after it is built.
// Perhaps a single well named function could be used instead, but this is more explicit and clear.
bool Terrain3DCompute::add_push_constant(const StringName &p_name, const Variant &p_value) {
	if (!is_defining()) {
		LOG(ERROR, "Cannot add push constant when not in defining state");
		return false;
	}
	return _shader_info.push_constants.set_data(p_name, p_value);
}

bool Terrain3DCompute::set_push_constant(const StringName &p_name, const Variant &p_value) {
	if (!is_ready()) {
		LOG(ERROR, "Cannot add push constant before shader is ready");
		return false;
	}
	return _shader_info.push_constants.set_data(p_name, p_value);
}

// Main thread stuff only
bool Terrain3DCompute::disconnect_callback(const StringName &p_uniform_name, const Callable &p_callback) {
	if (p_uniform_name.is_empty()) {
		LOG(ERROR, "Uniform name is empty");
		return false;
	}
	if (!p_callback.is_valid()) {
		LOG(ERROR, "Callback is invalid");
		return false;
	}
	if (!_shader_info.has_buffer(p_uniform_name)) {
		LOG(ERROR, "Uniform not registered");
		return false;
	}
	return _shader_info.add_callback(p_uniform_name, p_callback) == OK;
}

// Connect a callback to a storage buffer uniform. The callback will be called when the data in the storage buffer is updated. This is useful for reading back data from the compute shader without blocking the rendering thread.
// One callback per uniform is currently supported. If a callback is already connected to the uniform, it will be replaced with the new callback.
bool Terrain3DCompute::connect_callback(const StringName &p_uniform_name, const Callable &p_callback) {
	if (p_uniform_name.is_empty()) {
		LOG(ERROR, "Uniform name is empty");
		return false;
	}
	if (!p_callback.is_valid()) {
		LOG(ERROR, "Callback is invalid");
		return false;
	}
	if (!_shader_info.has_buffer(p_uniform_name)) {
		LOG(ERROR, "Uniform not registered");
		return false;
	}
	return _shader_info.add_callback(p_uniform_name, p_callback) == OK;
}

PackedFloat32Array Terrain3DCompute::get_storage_buffer_array(const StringName &p_uniform_name, const uint32_t p_offset, const uint32_t p_size) {
	if (!is_ready()) {
		LOG(ERROR, "Compute not ready");
		return PackedFloat32Array();
	}
	if (!_shader_info.get_rendering_device()) {
		LOG(ERROR, "Rendering device is not valid");
		return PackedFloat32Array();
	}
	if (_shader_info.is_global_device()) {
		LOG(ERROR, "Global RenderingDevice readback should always use request_storage_buffer_array()");
		return PackedFloat32Array();
	}
	if (!_shader_info.has_buffer(p_uniform_name)) {
		LOG(ERROR, "Buffer not found: " + String(p_uniform_name));
		return PackedFloat32Array();
	}
	if (!_compute_manager) {
		LOG(ERROR, "Compute manager is not valid");
		return PackedFloat32Array();
	}

	// We will support other uniform types in the future, but for now we only support storage buffers.
	const ComputeBufferInfo *buffer = _shader_info.get_buffer(p_uniform_name);
	if (!buffer) {
		LOG(ERROR, "Buffer info not found for buffer: " + String(p_uniform_name));
		return PackedFloat32Array();
	}
	if (!buffer->is_valid()) {
		LOG(ERROR, "Storage buffer is not valid for buffer: " + String(p_uniform_name));
		return PackedFloat32Array();
	}
	if (buffer->uniform_type != RenderingDevice::UNIFORM_TYPE_STORAGE_BUFFER) {
		LOG(ERROR, "Buffer is not a storage buffer: " + String(p_uniform_name));
		return PackedFloat32Array();
	}
	if (_compute_manager->work_submitted()) {
		if (_compute_manager->work_submitted() && !_compute_manager->sync_compute()) {
			LOG(ERROR, "Failed to synchronize compute device");
			return PackedFloat32Array();
		}
	}

	return _compute_manager->buffer_get_data(*buffer, p_offset, p_size);
}

// This is used to allocate a storage buffer for a uniform. Compute instances deal in floats so p_size is number of elements, not bytes.
bool Terrain3DCompute::allocate_storage_buffer(const StringName &p_name, const uint32_t p_size) {
	if (_shader_info.is_global_device()) {
		RS->call_on_render_thread(callable_mp(this, &Terrain3DCompute::_allocate_storage_buffer).bind(p_name, p_size));
		return true;
	}
	return _allocate_storage_buffer(p_name, p_size);
}

// This is used to assign an array of floats to a uniform.
bool Terrain3DCompute::set_uniform_array(const StringName &p_uniform_name, const PackedFloat32Array &p_data) {
	if (!is_ready()) {
		LOG(ERROR, "Compute instance is not available");
		return false;
	}

	if (p_data.is_empty()) {
		LOG(ERROR, "Cannot assign an empty array to uniform: ", p_uniform_name);
		return false;
	}

	const uint32_t target_size = static_cast<uint32_t>(p_data.size());

	if (_shader_info.is_global_device()) {
		RS->call_on_render_thread(callable_mp(this, &Terrain3DCompute::_set_storage_buffer_array).bind(p_uniform_name, target_size, 0, p_data));
		return true;
	}

	return _set_storage_buffer_array(p_uniform_name, target_size, 0, p_data);
}

// This is used to assign a pre-existing storage buffer to a uniform. The buffer must be created and managed externally, and the RID must be valid.
// This allows for more advanced use cases where the buffer is shared or managed outside of the compute instance (Such as sharing buffers between different compute instances).
bool Terrain3DCompute::set_uniform_buffer(const StringName &p_uniform_name, const RID &p_rid) {
	if (!is_ready()) {
		LOG(ERROR, "Compute instance is not available");
		return false;
	}
	if (!p_rid.is_valid()) {
		LOG(ERROR, "Cannot assign an invalid RID to uniform: ", p_uniform_name);
		return false;
	}
	if (_shader_info.is_global_device()) {
		RS->call_on_render_thread(callable_mp(this, &Terrain3DCompute::_set_storage_buffer_rid).bind(p_uniform_name, p_rid));
		return true;
	}

	return _set_storage_buffer_rid(p_uniform_name, p_rid);
}

PackedStringArray Terrain3DCompute::get_buffer_names() const { return _shader_info.get_buffer_names(); }

bool Terrain3DCompute::has_buffer(const StringName &p_uniform_name) const {
	return _shader_info.has_buffer(p_uniform_name);
}

bool Terrain3DCompute::create_uniform_sets() {
	if (!is_ready()) {
		LOG(ERROR, "Compute not yet initialized");
		return false;
	}
	if (_shader_info.is_global_device()) {
		// Can't return the result of the compute dispatch directly, since it will be executed on the render thread.
		RS->call_on_render_thread(callable_mp(this, &Terrain3DCompute::_update_uniform_sets));
	} else {
		return _update_uniform_sets();
	}
	return true;
}

bool Terrain3DCompute::queue_dispatch() {
	if (!is_ready()) {
		LOG(ERROR, "Compute not yet initialized");
		return false;
	}
	if (!_update_uniform_sets()) {
		LOG(ERROR, "Failed to create uniform sets");
		return false;
	}
	ComputeJobInfo job = ComputeJobInfo(_shader_info);
	return _compute_manager->queue_compute(job);
}

///////////////////////////
// Protected Functions
///////////////////////////

void Terrain3DCompute::_bind_methods() {
}
