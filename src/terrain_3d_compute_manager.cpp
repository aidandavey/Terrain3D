// Copyright © 2023-2026 Cory Petkovsek, Roope Palmroos, and Contributors.

#include "terrain_3d_compute_manager.h"
#include "logger.h"

///////////////////////////
// Private Functions
///////////////////////////

bool Terrain3DComputeManager::_initialize() {
	LOG(INFO, "Initializing ComputeManager");
	if (!_parse_shaders()) {
		LOG(ERROR, "Failed to parse shaders");
		return false;
	}

	LOG(DEBUG, "Setting compute rendering device - Local");
	if (!_rd_local) {
		LOG(DEBUG, "Creating rendering device");
		_rd_local = RS->create_local_rendering_device();
	}
	if (!_rd_local) {
		LOG(ERROR, "Local RenderingDevice unavailable");
		return false;
	}

	LOG(DEBUG, "Setting compute rendering device - Global");
	_rd_global = RenderingServer::get_singleton()->get_rendering_device();
	if (!_rd_global) {
		LOG(ERROR, "Global RenderingDevice unavailable");
		return false;
	}
	_staging_mutex.instantiate();
	_jobs_in_flight_mutex.instantiate();
	_gpu_resources_mutex.instantiate();
	_gpu_resource_refs_mutex.instantiate();
	return true;
}

bool Terrain3DComputeManager::_destroy() {
	LOG(INFO, "Destroying ComputeManager");

	if (_work_submitted && _rd_local) {
		_rd_local->sync();
	}

	for (const ComputeJobInfo &job : _job_queue_local) {
		unref_job(job);
	}
	_job_queue_local.clear();

	for (const ComputeJobInfo &job : _job_queue_global) {
		unref_job(job);
	}
	_job_queue_global.clear();

	_staging_mutex->lock();
	for (const ComputeJobInfo &job : _staging_jobs) {
		unref_job(job);
	}
	_staging_jobs.clear();
	_staging_mutex->unlock();

	_cleanup_retired_resources();

	if (_rd_local) {
		memdelete(_rd_local);
		_rd_local = nullptr;
	}
	_rd_global = nullptr;
	_status = Status::DESTROYED;
	return true;
}

////////////////////////////////
// Shader parsing and management
////////////////////////////////

// Adds shader source code to the shader sources map. Returns true if successful, false if the shader code is empty or the name already exists.
bool Terrain3DComputeManager::_parse_shaders() {
	_parse_shader(
#include "shaders/compute/compute_example.glsl"
			, "compute_example");

	_parse_shader(
#include "shaders/compute/compute_heightmap_noise.glsl"
			, "compute_heightmap");

	return !_shader_sources.is_empty();
}

bool Terrain3DComputeManager::_parse_shader(const String &p_shader_code, const String &p_name) {
	if (p_shader_code.is_empty()) {
		LOG(ERROR, "Shader code is empty for name: " + p_name);
		return false;
	}
	if (_shader_sources.has(p_name)) {
		LOG(WARN, "Shader source already exists for name: " + p_name + ". Overwriting.");
	}
	_shader_sources[p_name] = p_shader_code;
	return true;
}

////////////////////////////////
// GPU Resource Management
////////////////////////////////

Terrain3DComputeManager::GPUResourceInfo Terrain3DComputeManager::_create_gpu_resource(RenderingDevice *p_rd, const RID &p_rid, const String &p_name) {
	if (!p_rd) {
		LOG(ERROR, "Rendering device is not valid");
		return GPUResourceInfo();
	}
	if (!p_rid.is_valid()) {
		LOG(ERROR, "RID is not valid");
		return GPUResourceInfo();
	}
	GPUResourceInfo info(p_rd, p_rid, p_name);
	_gpu_resources_mutex->lock();
	_gpu_resources[p_rid] = info;
	_gpu_resources_mutex->unlock();
	return info;
}

void Terrain3DComputeManager::ref_resource(const GPUResourceInfo &p_info) {
	if (!p_info.is_valid()) {
		return;
	}
	const RID &rid = p_info.get_rid();
	_gpu_resource_refs_mutex->lock();
	if (!_gpu_resource_refs.has(rid)) {
		_gpu_resource_refs[rid] = 0;
	}
	_gpu_resource_refs[rid]++;
	_gpu_resource_refs_mutex->unlock();
}

void Terrain3DComputeManager::unref_resource(const GPUResourceInfo &p_info) {
	if (!p_info.is_valid()) {
		return;
	}
	const RID &rid = p_info.get_rid();
	_gpu_resource_refs_mutex->lock();
	if (!_gpu_resource_refs.has(rid)) {
		_gpu_resource_refs_mutex->unlock();
		LOG(ERROR, "Unref resource called for RID that is not in the reference map: ", rid);
		return;
	}
	if (_gpu_resource_refs[rid] > 0) {
		_gpu_resource_refs[rid]--;
	}
	_gpu_resource_refs_mutex->unlock();
}

void Terrain3DComputeManager::ref_job(const ComputeJobInfo &p_job) {
	ref_resource(p_job.shader_info.pipeline);
	ref_resource(p_job.shader_info.shader);
	for (const KeyValue<int, ComputeUniformSetInfo> &u_entry : p_job.shader_info.uniform_sets) {
		ref_resource(u_entry.value);
		for (const KeyValue<int, ComputeBufferInfo> &b_entry : u_entry.value.buffers) {
			ref_resource(b_entry.value);
		}
	}
}

void Terrain3DComputeManager::unref_job(const ComputeJobInfo &p_job) {
	unref_resource(p_job.shader_info.pipeline);
	unref_resource(p_job.shader_info.shader);
	for (const KeyValue<int, ComputeUniformSetInfo> &u_entry : p_job.shader_info.uniform_sets) {
		unref_resource(u_entry.value);
		for (const KeyValue<int, ComputeBufferInfo> &b_entry : u_entry.value.buffers) {
			unref_resource(b_entry.value);
		}
	}
}

uint32_t Terrain3DComputeManager::get_resource_ref_count(const GPUResourceInfo &p_info) const {
	if (!p_info.is_valid()) {
		return 0;
	}
	const RID &rid = p_info.get_rid();
	if (!_gpu_resource_refs.has(rid)) {
		return 0;
	}
	return _gpu_resource_refs[rid];
}

void Terrain3DComputeManager::_cleanup_retired_resources() {
	TypedArray<RID> to_remove;

	for (KeyValue<RID, GPUResourceInfo> &entry : _gpu_resources) {
		GPUResourceInfo &info = entry.value;
		if (info.is_retiring() &&
				get_resource_ref_count(info) == 0) {
			if (info.get_rendering_device()) {
				info.get_rendering_device()->free_rid(info.get_rid());
			}

			to_remove.push_back(entry.key);
		}
	}

	for (const RID &rid : to_remove) {
		_gpu_resources.erase(rid);
		_gpu_resource_refs.erase(rid);
	}
}

uint64_t Terrain3DComputeManager::_generate_job_id() {
	_next_job_id++;
	if (_next_job_id == 0) {
		_next_job_id++;
	}
	return _next_job_id;
}

// This runs on the rendering thread and flushes the staging jobs to the global compute job queue.
void Terrain3DComputeManager::_flush_staging_jobs() {
	LocalVector<Terrain3DCompute::ComputeJobInfo> jobs;
	// Lock the staging mutex to ensure that no new jobs are added to the staging queue while we are flushing the current jobs.
	_staging_mutex->lock();
	jobs = _staging_jobs;
	_staging_jobs.clear();
	_staging_mutex->unlock();

	for (const Terrain3DCompute::ComputeJobInfo &job : jobs) {
		_job_queue_global.push_back(job);
	}
}

bool Terrain3DComputeManager::_submit_compute() {
	if (!_rd_local) {
		return false;
	}
	if (is_destroying()) {
		LOG(ERROR, "Compute instance is being destroyed");
		return false;
	}
	if (!is_initialized()) {
		LOG(ERROR, "Compute not yet initialized");
		return false;
	}
	_rd_local->submit();
	_work_submitted = true;
	return true;
}

bool Terrain3DComputeManager::work_submitted() const {
	return _work_submitted;
}

bool Terrain3DComputeManager::_sync_compute() {
	if (!_rd_local) {
		return false;
	}
	if (is_destroying()) {
		LOG(ERROR, "Compute instance is being destroyed");
		return false;
	}
	if (!is_initialized()) {
		LOG(ERROR, "Compute not yet initialized");
		return false;
	}
	if (!_work_submitted) {
		return false;
	}
	_rd_local->sync();
	_work_submitted = false;
	//_on_work_complete();
	return true;
}

void Terrain3DComputeManager::_on_work_complete(
		const PackedByteArray &p_data,
		uint64_t p_job_id) {
	_jobs_in_flight_mutex->lock();
	if (!_jobs_in_flight.has(p_job_id)) {
		LOG(ERROR, "Job ID not found in jobs in flight: ", p_job_id);
		_jobs_in_flight_mutex->unlock();
		return;
	}
	bool last_job = false;
	ComputeJobInfo &job = _jobs_in_flight[p_job_id];
	unref_job(job);
	_jobs_in_flight.erase(p_job_id);
	last_job = _jobs_in_flight.is_empty();
	_jobs_in_flight_mutex->unlock();

	if (is_initialized()) {
		_cleanup_retired_resources();
	}
}

bool Terrain3DComputeManager::_dispatch_queue(RenderingDevice *rd) {
	LocalVector<Terrain3DCompute::ComputeJobInfo> &jobs = rd == _rd_global ? _job_queue_global : _job_queue_local;

	// Lock the staging mutex while we check if there are any staging jobs to flush to the global compute job queue.
	_staging_mutex->lock();
	if (_staging_jobs.size() > 0) {
		// Unlock the staging mutex before flushing the staging jobs to avoid deadlocks, since flushing will also lock the staging mutex.
		_staging_mutex->unlock();
		_flush_staging_jobs();
	} else {
		_staging_mutex->unlock();
	}

	int64_t list = rd->compute_list_begin();
	for (int i = 0; i < jobs.size(); i++) {
		Terrain3DCompute::ComputeJobInfo &job = jobs[i];
		job.job_id = _generate_job_id();
		job.list_id = list;

		LOG(MESG, "Dispatching Job ", i)

		// This should only be added if there are dependencies between compute jobs, which is not currently implemented. However, this is left here for future use.
		// We need to sort the jobs by their dependencies and add barriers between them to ensure that they are executed in the correct order. For now, we will just add a barrier between each job to ensure that they are executed in order.
		if (i > 0) {
			rd->compute_list_add_barrier(list);
		}
		// Bind pipeline
		rd->compute_list_bind_compute_pipeline(list, job.shader_info.pipeline.get_rid());
		// Bind uniform sets.
		for (const KeyValue<int, ComputeUniformSetInfo> &entry : job.shader_info.uniform_sets) {
			rd->compute_list_bind_uniform_set(list, entry.value.get_rid(), entry.key);
		}
		// Set push constants. - Should probably validate before we got here
		const PackedByteArray push_constants = job.shader_info.push_constants.get_bytes();
		LOG(MESG, "Push constant size: ", push_constants.size(), " bytes, job ID: ", job.job_id);
		LOG(MESG, push_constants);
		if (push_constants.is_empty()) {
			LOG(ERROR, "Missing push constants for job: ", job.job_id);
			continue;
		}
		rd->compute_list_set_push_constant(list, push_constants, push_constants.size());

		// get dispatch size from shader info and dispatch compute job.
		const Vector3i dispatch_size = job.shader_info.get_dispatch_size();
		rd->compute_list_dispatch(list, dispatch_size.x, dispatch_size.y, dispatch_size.z);
		job.status = Terrain3DCompute::ComputeJobStatus::SUBMITTED;
	}
	rd->compute_list_end();

	for (int i = 0; i < jobs.size(); i++) {
		ComputeJobInfo &job = jobs[i];

		_jobs_in_flight_mutex->lock();
		_jobs_in_flight[job.job_id] = job;
		_jobs_in_flight_mutex->unlock();
		for (const KeyValue<int, ComputeUniformSetInfo> &u_entry : job.shader_info.uniform_sets) {
			for (const KeyValue<int, ComputeBufferInfo> &b_entry : u_entry.value.buffers) {
				const ComputeBufferInfo &buffer = b_entry.value;
				for (const Callable &callback : buffer.callbacks) {
					if (!callback.is_valid()) {
						continue;
					}
					rd->buffer_get_data_async(buffer.get_rid(), callable_mp(this, &Terrain3DComputeManager::_on_buffer_data_received).bind(callback));
				}
			}
		}
		Callable callback = callable_mp(this, &Terrain3DComputeManager::_on_work_complete).bind(job.job_id);
		const RID &completion_buffer = job.shader_info.completion_buffer_rid;
		if (!completion_buffer.is_valid()) {
			LOG(DEBUG, "No completion buffer for job ID: ", job.job_id, " - marking complete immediately");
			_on_work_complete(PackedByteArray(), job.job_id);
			continue;
		}
		if (!callback.is_valid()) {
			LOG(ERROR, "Completion callback is not valid for job ID: ", job.job_id);
			_on_work_complete(PackedByteArray(), job.job_id);
			continue;
		}
		rd->buffer_get_data_async(completion_buffer, callback);
	}
	jobs.clear();
	return true;
}

// Could be used for asynchronous compute dispatches in the future, when implemented.
void Terrain3DComputeManager::_on_work_complete() {
	LOG(INFO, "Compute work complete");
}

///////////////////////////
// Public Functions
///////////////////////////

bool Terrain3DComputeManager::initialize() {
	if (is_initialized()) {
		LOG(ERROR, "Compute already initialized");
		return false;
	}
	if (is_destroying()) {
		LOG(ERROR, "Compute already destroyed");
		return false;
	}
	_status = Status::INITIALIZED;
	return _initialize();
}

bool Terrain3DComputeManager::destroy() {
	if (is_destroying() || is_destroyed()) {
		LOG(ERROR, "Compute shader cannot be destroyed more than once");
		return false;
	}
	_status = Status::DESTROYING;
	return _destroy();
}

const String Terrain3DComputeManager::get_shader_code(const String &p_name) const {
	if (!_shader_sources.has(p_name)) {
		LOG(ERROR, "Shader source not found for name: " + p_name);
		return "";
	}
	return _shader_sources[p_name];
}

bool Terrain3DComputeManager::queue_compute(const ComputeJobInfo &p_job) {
	if (!p_job.shader_info.get_rendering_device()) {
		LOG(WARN, "Compute job has no rendering device");
		return false;
	}
	ref_job(p_job);
	if (p_job.shader_info.get_rendering_device() == _rd_global) {
		// Stages jobs for the global compute job queue, which will be flushed to the global queue on the rendering thread.
		_staging_mutex->lock();
		_staging_jobs.push_back(p_job);
		_staging_mutex->unlock();
	} else {
		// These jobs are queued directly to the local compute job queue, which will be dispatched on the local rendering device.
		_job_queue_local.push_back(p_job);
	}
	return true;
}

////////////////////////
/// Resource Management
////////////////////////

void Terrain3DComputeManager::free_resource(GPUResourceInfo &p_info) {
	// This doesn;t do much, but we may need to run _free_resource on the rendering thread in the future, so we will leave this here for now.
	// In that case, we must only pass types which can be converted to Variant - suggest the RID directly.
	_free_resource(p_info);
}

void Terrain3DComputeManager::_free_resource(GPUResourceInfo &p_info) {
	if (!p_info.is_valid()) {
		LOG(ERROR, "GPU resource is not valid");
		return;
	}

	const RID &rid = p_info.get_rid();
	if (!_gpu_resources.has(rid)) {
		LOG(WARN, "GPU resource not registered: ", rid);
		return;
	}

	GPUResourceInfo &resource = _gpu_resources[rid];
	resource.mark_for_retirement();

	if (get_resource_ref_count(resource) == 0) {
		if (resource.get_rendering_device()) {
			resource.get_rendering_device()->free_rid(rid);
		}
		_gpu_resources.erase(rid);
		_gpu_resource_refs.erase(rid);
	}
	p_info = GPUResourceInfo();
}

bool Terrain3DComputeManager::sync_compute() {
	if (!_rd_local) {
		return false;
	}
	return _sync_compute();
}

bool Terrain3DComputeManager::dispatch_queued() {
	if (is_destroying()) {
		LOG(ERROR, "Compute instance is being destroyed");
		return false;
	}
	if (!is_initialized()) {
		LOG(ERROR, "Compute not yet initialized");
		return false;
	}

	if (_job_queue_local.size() > 0) {
		if (!_dispatch_queue(_rd_local)) {
			LOG(ERROR, "Failed to dispatch local compute queue");
			return false;
		}
		if (!_submit_compute()) {
			return false;
		}
	}
	_staging_mutex->lock();
	if (_staging_jobs.size() > 0) {
		RS->call_on_render_thread(callable_mp(this, &Terrain3DComputeManager::_dispatch_queue).bind(_rd_global));
	}
	_staging_mutex->unlock();
	return true;
}

////////////////////////////
// RID Management
////////////////////////////

Terrain3DComputeManager::GPUResourceInfo Terrain3DComputeManager::create_compute_pipeline(RenderingDevice *p_rd, const GPUResourceInfo &p_shader) {
	if (!p_rd) {
		LOG(ERROR, "Rendering device is not valid");
		return GPUResourceInfo();
	}
	if (!p_shader.is_valid()) {
		LOG(ERROR, "Shader is not valid");
		return GPUResourceInfo();
	}
	LOG(INFO, "Creating compute pipeline");
	const RID &rid = p_rd->compute_pipeline_create(p_shader.get_rid());
	if (!rid.is_valid()) {
		LOG(ERROR, "Failed to create compute pipeline");
		return GPUResourceInfo();
	}
	return _create_gpu_resource(p_rd, rid, "ComputePipeline" + String::num_int64(rid.get_id()));
}

Terrain3DComputeManager::ComputeBufferInfo Terrain3DComputeManager::_storage_buffer_create(RenderingDevice *p_rd, const uint32_t p_size, const PackedByteArray &p_data) {
	if (!p_rd) {
		LOG(ERROR, "Rendering device is not valid");
		return ComputeBufferInfo();
	}
	if (p_size == 0) {
		LOG(ERROR, "Storage buffer size cannot be zero");
		return ComputeBufferInfo();
	}
	if (!p_data.is_empty() && p_data.size() != p_size) {
		LOG(ERROR, "Initial data size must match buffer size - unless the buffer is empty");
		return ComputeBufferInfo();
	}
	const RID rid = p_rd->storage_buffer_create(p_size, p_data);
	if (!rid.is_valid()) {
		LOG(ERROR, "Failed to create storage buffer");
		return ComputeBufferInfo();
	}
	GPUResourceInfo gpu_info = _create_gpu_resource(p_rd, rid, "StorageBuffer" + String::num_int64(rid.get_id()));
	ComputeBufferInfo buffer_info;
	buffer_info.set_gpu_resource(gpu_info.get_rendering_device(), gpu_info.get_rid(), gpu_info.name);
	return buffer_info;
}

Terrain3DComputeManager::ComputeBufferInfo Terrain3DComputeManager::storage_buffer_create(RenderingDevice *p_rd, const uint32_t p_size, const PackedFloat32Array &p_data) {
	if (!p_data.is_empty() && p_data.size() != p_size) {
		LOG(ERROR, "Initial data size must match buffer size - unless the buffer is empty");
		return ComputeBufferInfo();
	}
	if (p_size > UINT32_MAX / sizeof(float)) {
		LOG(ERROR, "Buffer size exceeds uint32_t capacity");
		return ComputeBufferInfo();
	}
	const PackedByteArray &byte_data = p_data.to_byte_array();
	const uint32_t buffer_size = p_size * sizeof(float); // Specifically sizeof(float) here, not real_t (size varies by platform). GPU expects 4 byte floats
	return _storage_buffer_create(p_rd, buffer_size, byte_data);
}

Error Terrain3DComputeManager::buffer_update(RenderingDevice *p_rd, const GPUResourceInfo &p_resource, const uint32_t p_offset, const uint32_t p_size, const PackedFloat32Array &p_data) {
	if (p_data.size() != p_size) {
		LOG(ERROR, "Update data size does not match requested size");
		return ERR_INVALID_PARAMETER;
	}
	if (p_size > UINT32_MAX / sizeof(float) ||
			p_offset > UINT32_MAX / sizeof(float)) {
		LOG(ERROR, "Buffer size or offset exceeds uint32_t capacity");
		return ERR_INVALID_PARAMETER;
	}
	const PackedByteArray byte_data = p_data.to_byte_array();
	const uint32_t buffer_size = p_size * sizeof(float); // Specifically sizeof(float) here, not real_t (size varies by platform). GPU expects 4 byte floats
	const uint32_t buffer_offset = p_offset * sizeof(float); // Specifically sizeof(float) here, not real_t (size varies by platform). GPU expects 4 byte floats
	return _buffer_update(p_rd, p_resource, buffer_offset, buffer_size, byte_data);
}

Error Terrain3DComputeManager::_buffer_update(RenderingDevice *p_rd, const GPUResourceInfo &p_resource, const uint32_t p_offset, const uint32_t p_size, const PackedByteArray &p_data) {
	if (!p_rd) {
		LOG(ERROR, "Rendering device is not valid");
		return godot::Error::ERR_UNAVAILABLE;
	}
	if (!p_resource.is_valid()) {
		LOG(ERROR, "Resource is not valid");
		return godot::Error::ERR_CANT_RESOLVE;
	}
	if (p_data.size() != p_size) {
		LOG(ERROR, "Update data size does not match requested size");
		return ERR_INVALID_PARAMETER;
	}
	return p_rd->buffer_update(p_resource.get_rid(), p_offset, p_size, p_data);
}

void Terrain3DComputeManager::_on_buffer_data_received(const PackedByteArray &p_data, const Callable &p_callback) {
	if (!p_callback.is_valid()) {
		LOG(ERROR, "Callback is not valid");
		return;
	}
	if (p_data.is_empty()) {
		LOG(ERROR, "Buffer data is empty");
		return;
	}
	if (p_data.size() % 4 != 0) {
		LOG(ERROR, "Invalid buffer readback size: ", p_data.size());
		return;
	}
	const PackedFloat32Array result = p_data.to_float32_array();
	// Deliver the result to the callback.
	p_callback.call_deferred(result);
}

Terrain3DComputeManager::ComputeUniformSetInfo Terrain3DComputeManager::uniform_set_create(RenderingDevice *p_rd, const TypedArray<Ref<RDUniform>> &p_uniforms, GPUResourceInfo &p_shader, const uint32_t p_set) {
	if (!p_rd) {
		LOG(ERROR, "Rendering device is not valid");
		return ComputeUniformSetInfo();
	}
	if (p_uniforms.is_empty()) {
		LOG(ERROR, "No uniforms to create uniform set");
		return ComputeUniformSetInfo();
	}
	if (!p_shader.is_valid()) {
		LOG(ERROR, "Shader is not valid");
		return ComputeUniformSetInfo();
	}
	LOG(INFO, "Creating uniform set " + String::num_int64(p_set) + " for compute shader");
	const RID &uniform_set = p_rd->uniform_set_create(p_uniforms, p_shader.rid, p_set);
	if (!uniform_set.is_valid()) {
		LOG(ERROR, "Failed to create uniform set for compute shader");
		return ComputeUniformSetInfo();
	}
	GPUResourceInfo gpu_info = _create_gpu_resource(p_rd, uniform_set, "UniformSet" + String::num_int64(uniform_set.get_id()));
	ComputeUniformSetInfo uniform_info;
	uniform_info.set_gpu_resource(gpu_info.get_rendering_device(), gpu_info.get_rid(), gpu_info.name);
	uniform_info.set = p_set;
	return uniform_info;
}

Error Terrain3DComputeManager::buffer_get_data_async(RenderingDevice *p_rd, const GPUResourceInfo &p_resource, const Callable &call_back, const uint32_t p_offset, const uint32_t p_size) {
	if (!p_rd) {
		LOG(ERROR, "Rendering device is not valid");
		return Error::ERR_UNAVAILABLE;
	}
	if (!p_resource.is_valid()) {
		return Error::ERR_CANT_RESOLVE;
	}
	return p_rd->buffer_get_data_async(p_resource.get_rid(), call_back);
}

PackedByteArray Terrain3DComputeManager::_buffer_get_data_bytes(const ComputeBufferInfo &p_buffer, const uint32_t p_offset, const uint32_t p_size) {
	if (!p_buffer.get_rendering_device()) {
		LOG(ERROR, "Rendering device is not valid");
		return PackedByteArray();
	}
	if (!p_buffer.is_valid()) {
		LOG(ERROR, "Resource is not valid");
		return PackedByteArray();
	}
	return p_buffer.get_rendering_device()->buffer_get_data(p_buffer.get_rid(), p_offset, p_size);
}

PackedFloat32Array Terrain3DComputeManager::buffer_get_data(const ComputeBufferInfo &p_buffer, const uint32_t p_offset, const uint32_t p_size) {
	if (!p_buffer.is_valid()) {
		LOG(ERROR, "Resource is not valid");
		return PackedFloat32Array();
	}
	if (p_offset > p_buffer.size) {
		LOG(ERROR, "Offset exceeds buffer size");
		return PackedFloat32Array();
	}

	const uint32_t count = p_size == 0 ? p_buffer.size - p_offset : p_size;
	if (count > p_buffer.size - p_offset) {
		LOG(ERROR, "Requested range exceeds buffer size");
		return PackedFloat32Array();
	}
	const PackedByteArray bytes = _buffer_get_data_bytes(p_buffer, p_offset * sizeof(float), count * sizeof(float));
	return bytes.to_float32_array();
}

Ref<RDShaderSPIRV> Terrain3DComputeManager::shader_compile_spirv_from_source(RenderingDevice *p_rd, const Ref<RDShaderSource> &p_shader_source, bool p_allow_cache) {
	if (!p_rd) {
		LOG(ERROR, "Rendering device is not valid");
		return Ref<RDShaderSPIRV>();
	}
	if (!p_shader_source.is_valid()) {
		LOG(ERROR, "Shader source is not valid");
		return Ref<RDShaderSPIRV>();
	}
	return p_rd->shader_compile_spirv_from_source(p_shader_source, p_allow_cache);
}

Ref<RDShaderSPIRV> Terrain3DComputeManager::shader_compile_spirv_from_source(RenderingDevice *p_rd, const String &p_shader_source, bool p_allow_cache) {
	Ref<RDShaderSource> shader_source;
	shader_source.instantiate();
	shader_source->set_language(RenderingDevice::SHADER_LANGUAGE_GLSL);
	shader_source->set_stage_source(RenderingDevice::SHADER_STAGE_COMPUTE, p_shader_source);
	return shader_compile_spirv_from_source(p_rd, shader_source, p_allow_cache);
}

Terrain3DComputeManager::GPUResourceInfo Terrain3DComputeManager::shader_create_from_spirv(RenderingDevice *p_rd, const Ref<RDShaderSPIRV> &p_spirv_data, const String &p_name) {
	if (!p_rd) {
		LOG(ERROR, "Rendering device is not valid");
		return GPUResourceInfo();
	}
	if (!p_spirv_data.is_valid()) {
		LOG(ERROR, "SPIR-V data is not valid");
		return GPUResourceInfo();
	}
	const RID shader = p_rd->shader_create_from_spirv(p_spirv_data, p_name);
	if (!shader.is_valid()) {
		LOG(ERROR, "Failed to create shader from SPIR-V data");
		return GPUResourceInfo();
	}
	return _create_gpu_resource(p_rd, shader, p_name.to_pascal_case() + String::num_int64(shader.get_id()));
}

///////////////////////////
// Protected Functions
///////////////////////////

void Terrain3DComputeManager::_bind_methods() {
}
