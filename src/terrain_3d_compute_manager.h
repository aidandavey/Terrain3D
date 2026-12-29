// Copyright © 2023-2026 Cory Petkovsek, Roope Palmroos, and Contributors.

#ifndef TERRAIN3D_COMPUTE_MANAGER_CLASS_H
#define TERRAIN3D_COMPUTE_MANAGER_CLASS_H

#include "constants.h"
#include "godot_compat.h"
#include "terrain_3d_compute.h"

class Terrain3DComputeManager : public Object {
	GDCLASS(Terrain3DComputeManager, Object);
	CLASS_NAME();

	using GPUResourceInfo = Terrain3DCompute::GPUResourceInfo;
	using ComputeJobInfo = Terrain3DCompute::ComputeJobInfo;
	using ComputeBufferInfo = Terrain3DCompute::ComputeBufferInfo;
	using ComputeUniformSetInfo = Terrain3DCompute::ComputeUniformSetInfo;
	using ComputeShaderInfo = Terrain3DCompute::ComputeShaderInfo;

	enum class ComputeJobStatus {
		QUEUED,
		SUBMITTED,
	};

	enum class Status {
		UNINITIALIZED,
		INITIALIZED,
		DESTROYING,
		DESTROYED
	};

private:
	Status _status = Status::UNINITIALIZED;

	RenderingDevice *_rd_local = nullptr;
	RenderingDevice *_rd_global = nullptr;

	HashMap<String, String> _shader_sources; // Not currently used, but could be useful for importing glsl code from files or other sources in the future. For now, it is hard coded.

	const StringName COMPLETION_BUFFER_NAME = "compute_completion_buffer"; // This can be hidden away in future - it is only used to identify the buffer that is used to signal completion of a compute job.

	// GPU Resource Management

	Ref<CoreBind::Mutex> _gpu_resources_mutex;
	HashMap<RID, GPUResourceInfo> _gpu_resources;

	Ref<CoreBind::Mutex> _gpu_resource_refs_mutex;
	HashMap<RID, uint32_t> _gpu_resource_refs;

	// Jobs

	uint64_t _next_job_id = 0;
	Ref<CoreBind::Mutex> _jobs_in_flight_mutex;
	HashMap<uint32_t, ComputeJobInfo> _jobs_in_flight;

	LocalVector<ComputeJobInfo> _job_queue_local;
	LocalVector<ComputeJobInfo> _job_queue_global;

	Ref<CoreBind::Mutex> _staging_mutex;
	LocalVector<ComputeJobInfo> _staging_jobs; // Temporary staging queue for global device jobs, which will be flushed to the global queue on the main thread.

	bool _work_submitted = false; // May move to an enum to track whether work has been submitted to the local device or not. For now, it is a simple boolean flag.

	// Internal methods for managing GPU resources and jobs
	void ref_resource(const GPUResourceInfo &p_info);
	void unref_resource(const GPUResourceInfo &p_info);
	void ref_job(const ComputeJobInfo &p_job);
	void unref_job(const ComputeJobInfo &p_job);
	uint32_t get_resource_ref_count(const GPUResourceInfo &p_info) const;

	void _cleanup_retired_resources();

	uint64_t _generate_job_id();

	// Internal methods for importing glsl from disk and compiling into Terrain3D
	bool _parse_shaders();
	bool _parse_shader(const String &p_shader_code, const String &p_name);

	// Helper function that should create all RID resources, which are wrapped in a GPUResource
	Terrain3DComputeManager::GPUResourceInfo _create_gpu_resource(RenderingDevice *p_rd, const RID &p_rid, const String &p_name);

	void _free_resource(GPUResourceInfo &p_info);

	bool _initialize();
	bool _destroy();
	bool _submit_compute();

	bool _sync_compute();
	void _on_work_complete(const PackedByteArray &p_data, uint64_t p_job_id);
	bool _create_compute_pipeline();
	void _flush_staging_jobs();
	void _on_work_complete();

	// This runs on either thread - local or rendering - and dispatches the compute jobs in the queue to the appropriate rendering device.
	bool _dispatch_queue(RenderingDevice *rd);

	// Recieves the callback with data from the GPU buffer readback, and calls the user provided callback with the data.
	void _on_buffer_data_received(const PackedByteArray &p_data, const Callable &p_callback);

public:
	Terrain3DComputeManager() {}
	~Terrain3DComputeManager() { destroy(); }

	RenderingDevice *get_rendering_device_local() const { return _rd_local; }
	RenderingDevice *get_rendering_device_global() const { return _rd_global; }

	bool initialize();
	bool destroy();

	bool is_initialized() const { return _status == Status::INITIALIZED; }
	bool is_destroying() const { return _status == Status::DESTROYING; }
	bool is_destroyed() const { return _status == Status::DESTROYED; }

	const String get_shader_code(const String &p_name) const;

	bool queue_compute(const ComputeJobInfo &p_compute);
	bool dispatch_queued();
	bool sync_compute();
	bool work_submitted() const;

	void free_resource(GPUResourceInfo &p_info);

private:
	ComputeBufferInfo _storage_buffer_create(RenderingDevice *p_rd, const uint32_t p_size, const PackedByteArray &p_data);
	Error _buffer_update(RenderingDevice *p_rd, const GPUResourceInfo &p_resource, const uint32_t p_offset, const uint32_t p_size, const PackedByteArray &p_data);
	PackedByteArray _buffer_get_data_bytes(const ComputeBufferInfo &p_buffer, const uint32_t p_offset, const uint32_t p_size);

public:
	GPUResourceInfo create_compute_pipeline(RenderingDevice *p_rd, const GPUResourceInfo &p_shader);

	ComputeBufferInfo storage_buffer_create(RenderingDevice *p_rd, const uint32_t p_size, const PackedFloat32Array &p_data);

	Error buffer_update(RenderingDevice *p_rd, const GPUResourceInfo &p_resource, const uint32_t p_offset, const uint32_t p_size, const PackedFloat32Array &p_data);
	ComputeUniformSetInfo uniform_set_create(RenderingDevice *p_rd, const TypedArray<Ref<RDUniform>> &p_uniforms, GPUResourceInfo &p_shader, const uint32_t p_set);

	Error buffer_get_data_async(RenderingDevice *p_rd, const GPUResourceInfo &p_resource, const Callable &call_back, const uint32_t p_offset = 0U, const uint32_t p_size = 0U);
	PackedFloat32Array buffer_get_data(const ComputeBufferInfo &p_buffer, const uint32_t p_offset, const uint32_t p_size);

	Ref<RDShaderSPIRV> shader_compile_spirv_from_source(RenderingDevice *p_rd, const Ref<RDShaderSource> &p_shader_source, bool p_allow_cache = true);
	Ref<RDShaderSPIRV> shader_compile_spirv_from_source(RenderingDevice *p_rd, const String &p_shader_source, bool p_allow_cache = true);
	GPUResourceInfo shader_create_from_spirv(RenderingDevice *p_rd, const Ref<RDShaderSPIRV> &p_spirv_data, const String &p_name = String());

protected:
	static void _bind_methods();
};

#endif // TERRAIN3D_COMPUTE_MANAGER_CLASS_H