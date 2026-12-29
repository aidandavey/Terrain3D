// Copyright © 2023-2026 Cory Petkovsek, Roope Palmroos, and Contributors.

#ifndef TERRAIN3D_COMPUTE_CLASS_H
#define TERRAIN3D_COMPUTE_CLASS_H

#include "constants.h"
#include "godot_compat.h"

class Terrain3DComputeManager;

class Terrain3DCompute : public Object {
	GDCLASS(Terrain3DCompute, Object);
	CLASS_NAME();
	friend Terrain3DComputeManager;

public:
	enum class ComputeJobStatus {
		QUEUED,
		SUBMITTED,
	};

	enum class ComputeBufferPermissions {
		READ_ONLY,
		WRITE_ONLY,
		READ_WRITE,
	};

	enum class InitState {
		UNINITIALIZED,
		DEFINING,
		BUILDING,
		READY,
		DESTROYING,
		DESTROYED,
		FAILED,
	};

	String get_state_string(const InitState &p_state) const {
		switch (p_state) {
			case InitState::UNINITIALIZED:
				return "UNINITIALIZED";
			case InitState::DEFINING:
				return "DEFINING";
			case InitState::BUILDING:
				return "BUILDING";
			case InitState::READY:
				return "READY";
			case InitState::DESTROYING:
				return "DESTROYING";
			case InitState::DESTROYED:
				return "DESTROYED";
			case InitState::FAILED:
				return "FAILED";
			default:
				return "UNKNOWN";
		}
	}

	// The GPUResourceInfo struct is used to wrap the RID and the RenderingDevice pointer, and it is used to manage the lifetime of the resource.
	// RIDs must be created and destroyed on the same thread as the RenderingDevice that created them, so this struct is used to ensure that the RID is destroyed on the correct thread.
	struct GPUResourceInfo {
	public:
		StringName name = "";
		RenderingDevice *rendering_device = nullptr;
		RID rid;

		RID get_rid() const { return rid; }
		StringName get_name() const { return name; }

		bool _retire = false;

		GPUResourceInfo(RenderingDevice *p_rendering_device = nullptr, const RID &p_rid = RID(), const StringName &p_name = "") :
				rendering_device(p_rendering_device), rid(p_rid), name(p_name) {}

		RenderingDevice *get_rendering_device() const { return rendering_device; }
		bool is_valid() const { return rid.is_valid() && rendering_device != nullptr; }
		bool is_retiring() const { return _retire; }
		void mark_for_retirement() { _retire = true; }
		void set_gpu_resource(RenderingDevice *p_rendering_device = nullptr, const RID &p_rid = RID(), const StringName &p_name = "") {
			rendering_device = p_rendering_device;
			rid = p_rid;
			name = p_name;
		}
	};

	// The ParameterInfo struct is used to wrap the parameter information, including the name, type, value, alignment, and size of the parameter.
	struct ParameterInfo {
	private:
		bool _init = false;
		StringName _name;
		Variant::Type _type = Variant::Type::VARIANT_MAX;
		Variant _value;
		uint32_t _alignment_bytes = 0;
		uint32_t _size_bytes = 0;
		uint32_t _padding_bytes = 0;
		uint32_t _get_glsl_size(Variant p_value) const {
			switch (p_value.get_type()) {
				case Variant::Type::FLOAT:
					return 4;
				case Variant::Type::INT:
					return 4;
				case Variant::Type::VECTOR2:
					return 8;
				case Variant::Type::VECTOR3:
					return 12;
				case Variant::Type::VECTOR4:
					return 16;
				case Variant::Type::PACKED_FLOAT32_ARRAY:
					return p_value.operator PackedFloat32Array().size() * 4;
				default:
					return 0;
			}
		}
		uint32_t _get_glsl_alignment(Variant p_value) const {
			switch (p_value.get_type()) {
				case Variant::BOOL:
				case Variant::INT:
				case Variant::FLOAT:
					return 4;

				case Variant::VECTOR2:
				case Variant::VECTOR2I:
					return 8;

				case Variant::VECTOR3:
				case Variant::VECTOR3I:
				case Variant::VECTOR4:
				case Variant::VECTOR4I:
				case Variant::COLOR:
					return 16;

				default:
					return 0; // Unsupported type
			}
		}
		PackedByteArray _variant_to_bytes(const Variant &p_value) const {
			PackedByteArray bytes;

			switch (p_value.get_type()) {
				case Variant::FLOAT: {
					const float value = float(double(p_value));
					bytes.resize(sizeof(float));
					memcpy(bytes.ptrw(), &value, sizeof(float));
				} break;

				case Variant::INT: {
					const int32_t value = int32_t(int64_t(p_value));
					bytes.resize(sizeof(int32_t));
					memcpy(bytes.ptrw(), &value, sizeof(int32_t));
				} break;

				case Variant::BOOL: {
					const uint32_t value = bool(p_value) ? 1u : 0u;
					bytes.resize(sizeof(uint32_t));
					memcpy(bytes.ptrw(), &value, sizeof(uint32_t));
				} break;

				case Variant::VECTOR2: {
					const Vector2 value = p_value;
					const float data[2] = {
						float(value.x),
						float(value.y)
					};
					bytes.resize(sizeof(data));
					memcpy(bytes.ptrw(), data, sizeof(data));
				} break;
				case Variant::VECTOR3: {
					const Vector3 value = p_value;
					const float data[3] = {
						float(value.x),
						float(value.y),
						float(value.z)
					};
					bytes.resize(sizeof(data));
					memcpy(bytes.ptrw(), data, sizeof(data));
				} break;

				case Variant::VECTOR4: {
					const Vector4 value = p_value;
					const float data[4] = {
						float(value.x),
						float(value.y),
						float(value.z),
						float(value.w)
					};
					bytes.resize(sizeof(data));
					memcpy(bytes.ptrw(), data, sizeof(data));
				} break;

				case Variant::COLOR: {
					const Color value = p_value;
					const float data[4] = {
						value.r,
						value.g,
						value.b,
						value.a
					};
					bytes.resize(sizeof(data));
					memcpy(bytes.ptrw(), data, sizeof(data));
				} break;

				default:
					break;
			}

			return bytes;
		}

	public:
		ParameterInfo() {}
		ParameterInfo(const StringName &p_name, const Variant &p_value) :
				_name(p_name), _type(p_value.get_type()), _value(p_value), _init(true), _size_bytes(_get_glsl_size(p_value)), _alignment_bytes(_get_glsl_alignment(p_value)) {}
		uint32_t offset_bytes = 0;
		PackedByteArray get_bytes() const { return _variant_to_bytes(_value); }
		uint32_t get_alignment_bytes() const { return _alignment_bytes; }
		String get_name() const { return _name; }
		Variant::Type get_type() const { return _type; }
		Variant get_value() const { return _value; }
		bool set_value(const Variant &p_value) {
			if (p_value.get_type() != _type) {
				return false;
			}
			_value = p_value;
			return true;
		}
	};

	// Custom sorting function for ParameterInfo objects based on their alignment requirements. This is used to sort the parameters in descending order of alignment to ensure proper packing in the push constant.
	struct ParameterAlignmentSort {
		_FORCE_INLINE_ bool operator()(
				const ParameterInfo &a,
				const ParameterInfo &b) const {
			return a.get_alignment_bytes() > b.get_alignment_bytes();
		}
	};

	// The ComputePushConstantInfo struct is used to wrap the push constant information, including the parameter data, sorted data, and the byte array representation of the push constant.
	// It provides methods to set and get parameter values, build the push constant, and generate the GLSL declaration string for the push constant.
	struct ComputePushConstantInfo {
	private:
		bool _init = false;
		HashMap<StringName, ParameterInfo> _data;
		LocalVector<ParameterInfo> _sorted_data;
		PackedByteArray _bytes;
		uint32_t _align_up(uint32_t p_offset, uint32_t p_alignment) {
			return (p_offset + p_alignment - 1) & ~(p_alignment - 1);
		}

	public:
		bool set_data(const StringName &p_name, const Variant &p_value) {
			if (_data.has(p_name)) {
				if (!_data[p_name].set_value(p_value)) {
					ERR_PRINT("Failed to set push constant parameter '" + String(p_name) + "' with value of type " + Variant::get_type_name(p_value.get_type()) + ". Expected type: " + Variant::get_type_name(_data[p_name].get_type()));
					return false;
				}
				if (_init) {
					PackedByteArray bytes = _data[p_name].get_bytes();
					if (_data[p_name].offset_bytes + bytes.size() > _bytes.size()) {
						return false;
					}
					memcpy(_bytes.ptrw() + _data[p_name].offset_bytes, bytes.ptr(), bytes.size());
				}
				return true;
			}
			_data[p_name] = ParameterInfo(p_name, p_value);
			return true;
		}

		Variant get_data(const StringName &p_name) const {
			if (!_data.has(p_name)) {
				return Variant();
			} else {
				return _data[p_name].get_value();
			}
		}

		bool build() {
			// Sort the data by alignment requirements (largest alignment first) to ensure proper packing.

			for (const KeyValue<StringName, ParameterInfo> &entry : _data) {
				_sorted_data.push_back(entry.value);
			}
			_sorted_data.sort_custom<ParameterAlignmentSort>();

			PackedByteArray bytes;
			uint32_t current_offset = 0;
			for (const ParameterInfo &param : _sorted_data) {
				UtilityFunctions::print("Packing push constant parameter '" + String(param.get_name()) + "' of type " + Variant::get_type_name(param.get_type()) + " with alignment " + String::num_int64(param.get_alignment_bytes()) + " bytes.");
				const uint32_t aligned_offset = _align_up(current_offset, param.get_alignment_bytes());
				_data[param.get_name()].offset_bytes = aligned_offset;

				PackedByteArray param_bytes = param.get_bytes();
				UtilityFunctions::print("Parameter bytes size: " + String::num_int64(param_bytes.size()) + " bytes.");
				const uint32_t previous_size = bytes.size();
				bytes.resize(aligned_offset + param_bytes.size());

				// Zero only newly allocated bytes.
				for (uint32_t i = previous_size; i < bytes.size(); i++) {
					bytes[i] = 0;
				}

				memcpy(bytes.ptrw() + aligned_offset, param_bytes.ptr(), param_bytes.size());
				current_offset = aligned_offset + param_bytes.size();
			}
			if (bytes.size() > 128) {
				ERR_PRINT("Push constant size exceeds 128 bytes. Current size: " + String::num_int64(bytes.size()));
				return false;
			}
			_bytes = bytes;
			UtilityFunctions::print("Push constant built successfully. Total size: " + String::num_int64(_bytes.size()) + " bytes.");
			UtilityFunctions::print(_bytes);
			_init = true;
			return true;
		}

		String get_declaration_string() const {
			if (!_init) {
				return "\n PUSH CONSTANT WAS INVALID \n";
			}
			String declaration = "";
			declaration += "layout(push_constant, std430) uniform Parameters {\n";

			for (const ParameterInfo &param : _sorted_data) {
				const StringName &var_name = param.get_name();
				String var_type_str;
				switch (param.get_type()) {
					case Variant::Type::FLOAT:
						var_type_str = "float " + var_name;
						break;
					case Variant::Type::INT:
						var_type_str = "int " + var_name;
						break;
					case Variant::Type::VECTOR2:
						var_type_str = "vec2 " + var_name;
						break;
					case Variant::Type::VECTOR3:
						var_type_str = "vec3 " + var_name;
						break;
					case Variant::Type::VECTOR4:
						var_type_str = "vec4 " + var_name;
						;
						break;
					case Variant::Type::PACKED_FLOAT32_ARRAY:
						var_type_str = "float " + var_name + "[]";
						break;
					default:
						var_type_str = "unknown";
						break;
				}
				declaration += "    " + var_type_str + ";\n";
			}
			declaration += "} pc;\n";

			return declaration;
		}
		PackedByteArray get_bytes() const { return _bytes; }
	};

	// The ComputeBufferInfo struct is used to wrap the compute buffer information, including the buffer RID, size, and any other relevant information.
	struct ComputeBufferInfo : GPUResourceInfo {
		ComputeBufferInfo() {}
		ComputeBufferInfo(const StringName &p_name, const ComputeBufferPermissions &p_permissions, const RenderingDevice::UniformType &p_uniform_type, const Variant::Type &p_variant_type, const uint32_t &p_set, const uint32_t &p_binding, const uint32_t &p_size = 0U, const GPUResourceInfo &p_resource = GPUResourceInfo()) :
				GPUResourceInfo(p_resource), access_permission(p_permissions), uniform_type(p_uniform_type), variant_type(p_variant_type), set(p_set), binding(p_binding), size(p_size) {}

		ComputeBufferPermissions access_permission = ComputeBufferPermissions::READ_ONLY;
		RenderingDevice::UniformType uniform_type = RenderingDevice::UniformType::UNIFORM_TYPE_MAX;
		Variant::Type variant_type = Variant::Type::VARIANT_MAX;
		uint32_t set = 0;
		uint32_t binding = 0;
		uint32_t size = 0; // If a buffer, how many elements are in the buffer. If a single value, this is 1.
		TypedArray<Callable> callbacks;

		// A buffer may contain multiple parameters, which can be set and retrieved using the following methods.
		HashMap<StringName, ParameterInfo> data;

		bool set_data(const StringName &p_name, const Variant &p_value) {
			if (data.has(p_name)) {
				return data[p_name].set_value(p_value);
			}
			data[p_name] = ParameterInfo(p_name, p_value);
			return true;
		}

		Variant get_data(const StringName &p_name) const {
			if (!data.has(p_name)) {
				return Variant();
			} else {
				return data[p_name].get_value();
			}
		}

		bool add_callback(const Callable &p_callback) {
			if (!p_callback.is_valid()) {
				return false;
			}
			if (!callbacks.has(p_callback)) {
				callbacks.append(p_callback);
			}
			return true;
		}

		bool remove_callback(const Callable &p_callback) {
			if (!p_callback.is_valid()) {
				return false;
			}
			if (callbacks.has(p_callback)) {
				callbacks.erase(p_callback);
			}
			return true;
		}

		// Generates a GLSL declaration string for the buffer, including the layout, binding, and parameter types.
		String get_declaration_string() const {
			String declaration = "";
			declaration += "layout(set = " + String::num_int64(set);
			declaration += ", binding = " + String::num_int64(binding) + ", std430) ";
			declaration += "restrict buffer " + name.to_pascal_case() + " {\n";
			for (const KeyValue<StringName, ParameterInfo> &entry : data) {
				const StringName &var_name = entry.key;
				const ParameterInfo &var_value = entry.value;
				String var_type_str;
				switch (var_value.get_type()) {
					case Variant::Type::FLOAT:
						var_type_str = "float " + var_name;
						break;
					case Variant::Type::INT:
						var_type_str = "int " + var_name;
						break;
					case Variant::Type::VECTOR2:
						var_type_str = "vec2 " + var_name;
						break;
					case Variant::Type::VECTOR3:
						var_type_str = "vec3 " + var_name;
						break;
					case Variant::Type::VECTOR4:
						var_type_str = "vec4 " + var_name;
						;
						break;
					case Variant::Type::PACKED_FLOAT32_ARRAY:
						var_type_str = "float " + var_name + "[]";
						break;
					default:
						var_type_str = "unknown";
						break;
				}
				declaration += "    " + var_type_str + ";\n";
			}
			declaration += "} " + name + ";\n";

			return declaration;
		}

		// Might be unused...? TODO: Check it out
		PackedByteArray get_data_as_bytes() const {
			PackedFloat32Array floats;
			for (const KeyValue<StringName, ParameterInfo> &entry : data) {
				const ParameterInfo &var_value = entry.value;
				switch (var_value.get_type()) {
					case Variant::Type::FLOAT: {
						float value = var_value.get_value();
						floats.append(value);
						break;
					}
					case Variant::Type::VECTOR2: {
						Vector2 value = var_value.get_value();
						floats.append_array({ value.x, value.y });
						break;
					}
					case Variant::Type::VECTOR3: {
						Vector3 value = var_value.get_value();
						floats.append_array({ value.x, value.y, value.z });
						break;
					}
					case Variant::Type::VECTOR4: {
						Vector4 value = var_value.get_value();
						floats.append_array({ value.x, value.y, value.z, value.w });
						break;
					}
					case Variant::Type::PACKED_FLOAT32_ARRAY: {
						PackedFloat32Array value = var_value.get_value();
						floats.append_array(value);
						break;
					}
					default:
						break;
				}
			}
			PackedByteArray bytes = floats.to_byte_array();
			return bytes;
		}
	};

	// The ComputeUniformSetInfo struct is used to wrap the compute uniform set information, including the uniform set RID, size, and any other relevant information.
	struct ComputeUniformSetInfo : GPUResourceInfo {
		uint32_t set = 0;
		HashMap<int, ComputeBufferInfo> buffers;

		bool has_buffer(const StringName &p_name) const {
			for (const KeyValue<int, ComputeBufferInfo> &entry : buffers) {
				if (entry.value.name == p_name) {
					return true;
				}
			}
			return false;
		}
		bool has_buffer_binding(const uint32_t &p_binding) const {
			buffers.size();
			return buffers.has(p_binding);
		}
		uint32_t get_buffer_count() const {
			return buffers.size();
		}
		LocalVector<ComputeBufferInfo> get_buffers() const {
			LocalVector<ComputeBufferInfo> buffer_list;
			for (const KeyValue<int, ComputeBufferInfo> &entry : buffers) {
				buffer_list.push_back(entry.value);
			}
			return buffer_list;
		}
		TypedArray<Ref<RDUniform>> get_uniforms_array() const {
			TypedArray<Ref<RDUniform>> uniforms;
			for (const ComputeBufferInfo &buffer_info : get_buffers()) {
				Ref<RDUniform> uniform;
				uniform.instantiate();
				uniform->set_uniform_type(buffer_info.uniform_type);
				uniform->set_binding(buffer_info.binding);
				uniform->add_id(buffer_info.get_rid());
				uniforms.push_back(uniform);
			}
			return uniforms;
		}

		ComputeBufferInfo *get_buffer(const StringName &p_name) {
			for (KeyValue<int, ComputeBufferInfo> &entry : buffers) {
				if (entry.value.name == p_name) {
					return &entry.value;
				}
			}
			return nullptr;
		}
	};

	// The ComputeShaderInfo struct is used to wrap the compute shader information, including the shader RID, source code, and any other relevant information.
	struct ComputeShaderInfo : GPUResourceInfo {
	private:
		bool _global_device = false;
		Terrain3DCompute *_compute_instance = nullptr;

	public:
		ComputeShaderInfo() {}
		ComputeShaderInfo(const bool p_global_device, Terrain3DCompute *p_instance) :
				_global_device(p_global_device), _compute_instance(p_instance) {}

		StringName name;
		String main_source_code = "void main() {\n\n}\n";

		GPUResourceInfo pipeline = GPUResourceInfo();
		GPUResourceInfo shader = GPUResourceInfo();
		RID completion_buffer_rid;

		// The layout defined in the shader file - is parsed from the shader code and used to calculate the dispatch size
		Vector3i local_size = Vector3i(1, 1, 1);
		// The dimensions of the data to be processed - is set by the user and used to calculate the dispatch size
		Vector3i data_size = Vector3i(1, 1, 1);

		ComputePushConstantInfo push_constants;
		HashMap<int, ComputeUniformSetInfo> uniform_sets;
		HashMap<StringName, ComputeBufferInfo *> buffers;

		Terrain3DCompute *get_compute_instance() { return _compute_instance; }

		bool is_global_device() const { return _global_device; }

		Vector3i get_dispatch_size() {
			return Vector3i(
					(data_size.x + local_size.x - 1) / local_size.x,
					(data_size.y + local_size.y - 1) / local_size.y,
					(data_size.z + local_size.z - 1) / local_size.z);
		}

		TypedArray<StringName> get_buffer_names() const {
			TypedArray<StringName> uniform_names;
			for (const KeyValue<int, ComputeUniformSetInfo> &uniform_set : uniform_sets) {
				for (const KeyValue<int, ComputeBufferInfo> &buffer_entry : uniform_set.value.buffers) {
					const ComputeBufferInfo &buffer_info = buffer_entry.value;
					if (!buffers.has(buffer_info.name)) {
						uniform_names.push_back(buffer_info.name);
					}
				}
			}
			return uniform_names;
		}

		bool has_buffer(const StringName &p_name) const {
			return buffers.has(p_name);
		}

		bool has_uniform_set(const uint32_t &p_set) const {
			return uniform_sets.has(p_set);
		}

		ComputeUniformSetInfo *get_uniform_set(const uint32_t &p_set) {
			if (!uniform_sets.has(p_set)) {
				return nullptr;
			}
			return &uniform_sets[p_set];
		}

		bool invalidate_uniform_set(const uint32_t &p_set) {
			if (!uniform_sets.has(p_set)) {
				return false;
			}
			uniform_sets[p_set] = ComputeUniformSetInfo();
			return true;
		}

		ComputeBufferInfo *get_buffer(const StringName &p_name) {
			if (!buffers.has(p_name)) {
				return nullptr;
			}
			return buffers[p_name];
		}

		void set_buffer(const StringName &p_name, ComputeBufferInfo &p_info) {
			buffers[p_name] = &p_info;
		}

		void destroy() {
			for (KeyValue<int, ComputeUniformSetInfo> &uniform_set : uniform_sets) {
				ComputeUniformSetInfo &set_info = uniform_set.value;
				if (set_info.is_valid()) {
					set_info.mark_for_retirement();
				}
				for (KeyValue<int, ComputeBufferInfo> &buffer_entry : set_info.buffers) {
					ComputeBufferInfo &buffer_info = buffer_entry.value;
					if (buffer_info.is_valid()) {
						buffer_info.mark_for_retirement();
					}
				}
			}
			if (pipeline.is_valid()) {
				pipeline.mark_for_retirement();
			}
			if (shader.is_valid()) {
				shader.mark_for_retirement();
			}
			uniform_sets.clear();
			buffers.clear();
		}

		String get_local_size_string() const {
			return "local_size_x = " + String::num_int64(local_size.x) + ", local_size_y = " + String::num_int64(local_size.y) + ", local_size_z = " + String::num_int64(local_size.z);
		}

		Error add_callback(const StringName &p_buffer_name, const Callable &p_callback) {
			if (p_buffer_name.is_empty()) {
				return Error::ERR_INVALID_PARAMETER;
			}
			if (!p_callback.is_valid()) {
				return Error::ERR_INVALID_PARAMETER;
			}
			for (KeyValue<int, ComputeUniformSetInfo> &uniform_set : uniform_sets) {
				for (KeyValue<int, ComputeBufferInfo> &buffer_entry : uniform_set.value.buffers) {
					ComputeBufferInfo &buffer_info = buffer_entry.value;
					if (buffer_info.name == p_buffer_name) {
						buffer_info.add_callback(p_callback);
						return Error::ERR_DOES_NOT_EXIST;
					}
				}
			}
			return OK;
		}

		Error remove_callback(const StringName &p_buffer_name, const Callable &p_callback) {
			if (p_buffer_name.is_empty()) {
				return Error::ERR_INVALID_PARAMETER;
			}
			if (!p_callback.is_valid()) {
				return Error::ERR_INVALID_PARAMETER;
			}
			for (KeyValue<int, ComputeUniformSetInfo> &uniform_set : uniform_sets) {
				for (KeyValue<int, ComputeBufferInfo> &buffer_entry : uniform_set.value.buffers) {
					ComputeBufferInfo &buffer_info = buffer_entry.value;
					if (buffer_info.name == p_buffer_name) {
						if (!buffer_info.callbacks.has(p_callback)) {
							return Error::ERR_DOES_NOT_EXIST;
						}
						buffer_info.callbacks.erase(p_callback);
						return OK;
					}
				}
			}
			return Error::ERR_DOES_NOT_EXIST;
		}

		Error add_buffer(const ComputeBufferInfo &p_info) {
			ComputeUniformSetInfo &uniform_set_info = uniform_sets[p_info.set];
			if (uniform_set_info.buffers.has(p_info.binding)) {
				return Error::ERR_ALREADY_EXISTS;
			}
			if (has_buffer(p_info.name)) {
				return Error::ERR_ALREADY_EXISTS;
			}

			uniform_set_info.buffers[p_info.binding] = p_info;
			buffers[p_info.name] = &uniform_set_info.buffers[p_info.binding];

			return OK;
		}

		Error add_buffer(const StringName &p_name, const RenderingDevice::UniformType &p_uniform_type, const Variant::Type &p_variant_type, const uint32_t &p_size, const uint32_t &p_set, const uint32_t &p_binding) {
			ComputeBufferInfo info = ComputeBufferInfo();
			info.name = p_name;
			info.uniform_type = p_uniform_type;
			info.variant_type = p_variant_type;
			info.set = p_set;
			info.binding = p_binding;
			info.size = p_size;
			return add_buffer(info);
		}

		void buffer_add_parameter(const StringName &p_buffer_name, const StringName &p_param_name, const Variant &p_value) {
			for (KeyValue<int, ComputeUniformSetInfo> &uniform_set : uniform_sets) {
				for (KeyValue<int, ComputeBufferInfo> &buffer_entry : uniform_set.value.buffers) {
					ComputeBufferInfo &buffer_info = buffer_entry.value;
					if (buffer_info.name == p_buffer_name) {
						buffer_info.set_data(p_param_name, p_value);
						return;
					}
				}
			}
		}

		String get_source_code() const {
			String code = "#version 450\n\n";
			code += "// Invocations in the (x, y, z) dimension\n";
			code += "layout(" + get_local_size_string() + ") in;\n\n";

			for (const KeyValue<int, ComputeUniformSetInfo> &uniform_set : uniform_sets) {
				for (const KeyValue<int, ComputeBufferInfo> &uniform_entry : uniform_set.value.buffers) {
					const ComputeBufferInfo &uniform = uniform_entry.value;
					code += uniform.get_declaration_string() + "\n";
				}
			}
			code += push_constants.get_declaration_string() + "\n";
			code += "// The code we want to execute in each invocation\n";
			code += main_source_code;
			return code;
		}

		bool is_valid() const {
			if (local_size.x <= 0 || local_size.y <= 0 || local_size.z <= 0) {
				return false;
			}
			if (!pipeline.is_valid() && !shader.is_valid()) {
				return false;
			}
			for (const KeyValue<int, ComputeUniformSetInfo> &uniform_set : uniform_sets) {
				for (const KeyValue<int, ComputeBufferInfo> &buffer_entry : uniform_set.value.buffers) {
					const ComputeBufferInfo &buffer_info = buffer_entry.value;
					if (!buffer_info.is_valid()) {
						return false;
					}
				}
			}
			return true;
		}
	};

	// The ComputeJobInfo struct is used to wrap the compute job information, including the job ID, status, and any other relevant information.
	struct ComputeJobInfo {
	public:
		ComputeJobInfo() {}
		ComputeJobInfo(
				ComputeShaderInfo &p_shader_info) :
				shader_info(p_shader_info) {};

		ComputeJobStatus status = ComputeJobStatus::QUEUED;
		ComputeShaderInfo shader_info;
		uint64_t job_id = 0;
		uint64_t list_id = 0;

		bool is_valid() {
			return shader_info.is_valid();
		}
	};

private:
	InitState _init_state = InitState::UNINITIALIZED;

	//	const String buffer_declaration = "layout(set = " + String::num_int64(max_set) + ", binding = 0, std430) restrict buffer " + COMPLETION_BUFFER_NAME.to_pascal_case() + " {\n\tfloat data[];\n} " + COMPLETION_BUFFER_NAME + ";\n";
	//	const String buffer_usage = COMPLETION_BUFFER_NAME + String(".data[0] = 1.0;\n ");

	const StringName COMPLETION_BUFFER_NAME = "compute_completion_buffer";
	GPUResourceInfo _completion_buffer = GPUResourceInfo();

	Terrain3DComputeManager *_compute_manager = nullptr;

	bool _submit_requested = false;
	bool _sync_requested = false;

	ComputeShaderInfo _shader_info;

	void _free_resource(GPUResourceInfo &p_resource);

	// p_size: Desired total buffer capacity in float elements. If zero, uses the minimum capacity required by p_offset + p_data.size().
	// p_offset: Starting element index for writing p_data.
	// p_data: Float elements to write.
	bool _set_storage_buffer_array(const StringName &p_buffer_name, const uint32_t p_size, const uint32_t p_offset = 0U, const PackedFloat32Array &p_data = PackedFloat32Array());

	bool _compile_shader();

	bool _allocate_storage();

	bool _allocate_storage_buffer(const StringName &p_name, const uint32_t p_size);

	bool _add_uniform(const ComputeBufferInfo &p_info);

	bool _update_uniform_sets();

	// Calls into the rendering device to create a uniform set for the given ComputeUniformSetInfo.
	bool _create_uniform_set(const ComputeUniformSetInfo &p_set);

	// Binds our shader to an external buffer RID
	bool _set_storage_buffer_rid(const StringName &p_name, const RID &p_rid);

	// Calls into the rendering device to create the compute pipeline for the shader. Called once while building.
	bool _create_compute_pipeline();

	bool _destroy();

public:
	Terrain3DCompute() {}
	~Terrain3DCompute() { destroy(); }

	bool initialize(Terrain3DComputeManager *p_compute_manager, const String &p_name, bool p_global_device);
	bool destroy();
	bool build();

	bool is_uninitialized() const { return _init_state == InitState::UNINITIALIZED; }
	bool is_defining() const { return _init_state == InitState::DEFINING; }
	bool is_building() const {
		return _init_state == InitState::BUILDING;
	}
	bool is_ready() const {
		return _init_state == InitState::READY;
	}
	bool is_destroying() const {
		return _init_state == InitState::DESTROYING;
	}
	bool is_destroyed() const {
		return _init_state == InitState::DESTROYED;
	}
	bool set_state(const InitState &p_state);

	bool add_uniform(const StringName &p_name, const RenderingDevice::UniformType &p_uniform_type, const Variant::Type &p_variant_type, const uint32_t &p_set, const uint32_t &p_binding);
	bool buffer_add_parameter(const StringName &p_buffer_name, const StringName &p_param_name, const Variant &p_value);
	bool add_push_constant(const StringName &p_name, const Variant &p_value);
	bool set_push_constant(const StringName &p_name, const Variant &p_value);

	bool _set_main_code(const String &p_code) {
		_shader_info.main_source_code = p_code;
		return true;
	}

	// Number of work groups per thread
	// Set only while defining
	bool set_local_size(const Vector3i &p_local_size);
	// The number of elements in the processing buffer.
	// It could be array::size(), or it could be the resolution of a texture (width * height * depth)
	// Can be changed at any time, but must be set before dispatching the compute shader.
	bool set_data_size(const Vector3i &p_size);

	// Callback management for buffer readback. Callbacks are called when the compute shader has finished executing and the buffer data is ready to be read back.
	// The callable will recieve a PackedFloat32Array containing the data from the buffer. The callback will be called on the main thread.
	// In future, we should support passing in the size and offset of the data to read back, so that we can read back only a portion of the buffer if desired.
	bool disconnect_callback(const StringName &p_uniform_name, const Callable &p_callback);
	bool connect_callback(const StringName &p_uniform_name, const Callable &p_callback);

	bool create_uniform_sets();

	// Enqueues the dispatch with the manager
	bool queue_dispatch();

	// Offset and size are specified in elements (32-bit floats), not bytes.
	bool set_storage_buffer_array(const StringName &p_name, const PackedFloat32Array &p_data, const uint32_t p_offset = 0U, const uint32_t p_size = 0U);

	// Used for reading back the data from a storage buffer uniform. This is only valid for local rendering devices, as global rendering devices do not support readback.
	// This is a blocking call and should be used with caution, as it may stall the rendering pipeline. Prefer callbacks for non-blocking readback.
	// Offset and size are specified in elements (32-bit floats), not bytes.
	// If size is 0, reads all remaining elements from offset to the end of the buffer.
	PackedFloat32Array get_storage_buffer_array(const StringName &p_uniform_name, const uint32_t p_offset = 0U, const uint32_t p_size = 0U);

	// Use during set up to ensure your output buffer has been allocated, since we don't bind any data to it.
	bool allocate_storage_buffer(const StringName &p_name, const uint32_t p_size);

	bool set_uniform_array(const StringName &p_uniform_name, const PackedFloat32Array &p_data);

	bool set_uniform_buffer(const StringName &p_uniform_name, const RID &p_rid);

	PackedStringArray get_buffer_names() const;
	bool has_buffer(const StringName &p_uniform_name) const;

	void set_submit_requested(bool p_requested) { _submit_requested = p_requested; }
	bool get_submit_requested() const { return _submit_requested; }

	void set_sync_requested(bool p_requested) { _submit_requested = p_requested; }
	bool get_sync_requested() const { return _submit_requested; }

protected:
	static void _bind_methods();
};

#endif // TERRAIN3D_COMPUTE_CLASS_H