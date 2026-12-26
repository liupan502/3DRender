//
// Created by zhida.ji1 on 2022/8/8.
//

#pragma once
#include <vector>
#include <map>
#include <memory>
#include <array>
#include <cstdint>
#include <string>
#include <string.h>
#include <unordered_map>
#include <scenegraph/component.h>
#include "texture.h"
#include "glm/glm.hpp"
#include <json/json.h>

namespace zr
{
    namespace core
    {
        class MaterialPackage;
    }

    namespace sg
    {
        enum class MaterialParamType : uint8_t
        {
            Float,
            Int,
            Vec2,
            Vec3,
            Vec4,
            Mat4
        };

        struct MaterialParam
        {
            std::string name;
            MaterialParamType type{MaterialParamType::Float};
            uint32_t offset{0};
            uint32_t size{0};
            std::array<float, 16> values{};
        };

        struct MaterialTextureSlot
        {
            std::string name;
            uint32_t binding{0};
            std::shared_ptr<Texture> texture;
            std::string path;
        };

        struct MaterialShaderDesc
        {
            bool is_custom{false};
            bool lit{true};
            bool builtin{false};
            std::string shader_key;
            std::string vertex_shader_path;
            std::string fragment_shader_path;
            std::string shader_package;
            uint32_t param_block_size{0};
            /// Descriptor binding resolved from package metadata for the
            /// MaterialParams block (0 when the shader declares no params).
            uint32_t param_block_binding{0};
            /// Reflected binding name -> binding number map from the package.
            std::unordered_map<std::string, uint32_t> bindings;
            uint64_t layout_hash{0};
            std::vector<MaterialParam> params;
            std::vector<MaterialTextureSlot> textures;

            bool operator<(const MaterialShaderDesc& other) const;

            bool find_binding(const std::string& name, uint32_t& out_binding) const {
                auto it = bindings.find(name);
                if (it == bindings.end()) {
                    return false;
                }
                out_binding = it->second;
                return true;
            }
            uint32_t binding_or(const std::string& name, uint32_t fallback) const {
                auto it = bindings.find(name);
                return it == bindings.end() ? fallback : it->second;
            }
        };

        class Material : public Component
        {
        public:
            struct PbrParams
            {
                float roughness;
                float ior;
                float metallic;
                float clear_coat;
                float clear_coat_roughness;
                // float ambient_occlusion;
                // alignas(16) glm::vec3 emissive;
                PbrParams()
                {
                    roughness = 0.5;
                    ior = 1.5;
                    metallic = 0.5;
                    clear_coat = 0.0;
                    clear_coat_roughness = 0.5;
                }


           
           
            };

            struct FragmentUniformBufferObject
            {
                glm::vec4 emissive_color;
                glm::vec4 jitter_info;
                glm::vec4 base_color_factor;
                // x = receive shadow, y = alpha cutoff, z = alpha mask, w = cast shadow.
                glm::vec4 shadow_params;
                glm::vec4 texture_params;
            };

            struct MaterialAbility
            {
                uint32_t enable_blend : 1;
                uint32_t enable_texture : 1;
                uint32_t enable_color : 1;
                uint32_t enable_shadow : 1;
                uint32_t enable_light : 1;
                uint32_t enable_normal_map : 1;
                uint32_t enable_specular : 1;
                uint32_t enable_skin : 1;
                uint32_t enable_pbr : 1;
                uint32_t enable_environment : 1;
                uint32_t enable_transparent : 1;
                uint32_t cull_mode : 2;
                uint32_t enable_depth : 1;
                uint32_t enable_depth_write : 1;
                uint32_t enable_uv1 : 1;
                uint32_t enable_two_sided : 1;

                uint32_t get_val() const
                {
                    uint32_t val = 0;

                    val = (val << 1) | (enable_blend);       // 1
                    val = (val << 1) | (enable_texture);     // 2
                    val = (val << 1) | (enable_color);       // 3
                    val = (val << 1) | (enable_shadow);      // 4
                    val = (val << 1) | (enable_light);       // 5
                    val = (val << 1) | (enable_normal_map);  // 6
                    val = (val << 1) | (enable_specular);    // 7
                    val = (val << 1) | (enable_skin);        // 8
                    val = (val << 1) | (enable_pbr);         // 9
                    val = (val << 1) | (enable_environment); // 10
                    val = (val << 1) | (enable_transparent); // 11
                    val = (val << 2) | (cull_mode);          // 13
                    val = (val << 1) | (enable_depth);       // 14
                    val = (val << 1) | (enable_depth_write); // 15
                    val = (val << 1) | (enable_uv1);         // 16
                    val = (val << 1) | (enable_two_sided);   // 17
                    return val;
                }

                void reset()
                {
                    memset(this, 0, sizeof(MaterialAbility));
                }
            };

        public:
            Material(Node *node);
            virtual std::type_index get_type() const override;
            void update_texture(TextureType type, std::shared_ptr<Texture> tex);
            std::shared_ptr<Texture> get_tex(TextureType type);
            void set_light_enabled(bool enabled);
            bool get_light_enabled() const;

            void set_color_enabled(bool enabled);
            bool get_color_enabled() const;

            void set_base_color_factor(const glm::vec4& base_color_factor);
            glm::vec4 get_base_color_factor() const;

            bool get_skin_enabled() const;
            void set_skin_enabled(bool enabled);

            bool get_transparent_enabled() const;
            void set_transparent_enabled(bool enabled);

            bool get_blend_enabled() const;
            void set_blend_enabled(bool enabled);

            bool get_depth_enabled() const;
            void set_depth_enabled(bool enabled);

            bool get_depth_write_enabled() const;
            void set_depth_write_enabled(bool enabled);

            bool get_uv1_enabled() const;
            void set_uv1_enabled(bool enabled);

            bool get_two_sided_enabled() const;
            void set_two_sided_enabled(bool enabled);

            float get_occlusion_strength() const;
            void set_occlusion_strength(float strength);
            void set_occlusion_uv1(bool enabled);
            void set_emissive_uv1(bool enabled);

            bool get_cast_shadow_enabled() const;
            void set_cast_shadow_enabled(bool enabled);
            bool get_receive_shadow_enabled() const;
            void set_receive_shadow_enabled(bool enabled);
            bool get_alpha_mask_enabled() const;
            void set_alpha_mask_enabled(bool enabled);
            float get_alpha_cutoff() const;
            void set_alpha_cutoff(float cutoff);

            int get_cull_mode() const;

            /*
                0 for cull none
                1 for cull front
                2 for cull back
                3 for cull front and back
            */
            void set_cull_mode(int cull_mode);

            inline MaterialAbility get_ability() const { return _ability; };

            inline bool is_custom() const { return _shader_desc.is_custom; };
            inline bool is_builtin() const { return _shader_desc.builtin; };
            inline const MaterialShaderDesc& get_shader_desc() const { return _shader_desc; };

            /// Populate the material with one of the engine-provided default
            /// shaders. Built-in materials follow exactly the same rules as any
            /// custom .mat material, they are just authored by the engine.
            void apply_builtin_shader(bool lit);
            inline std::vector<MaterialTextureSlot>& get_custom_textures() { bump_version(); return _shader_desc.textures; };
            inline const std::vector<MaterialTextureSlot>& get_custom_textures() const { return _shader_desc.textures; };

            /// Serialized custom parameter block (same bytes uploaded to the GPU).
            std::vector<uint8_t> get_custom_param_data() const;

            void set_custom_shader(const std::string& vertex_shader_path,
                                   const std::string& fragment_shader_path,
                                   const std::string& shader_key,
                                   const std::string& shader_package);
            void add_custom_param(const MaterialParam& param);
            void set_custom_texture(const std::string& name, uint32_t binding,
                                    std::shared_ptr<Texture> texture,
                                    const std::string& path = "");
            void set_custom_layout(const std::vector<MaterialParam>& params,
                                   uint32_t param_block_size);

            inline PbrParams get_pbr_params() const { return _pbr_params; };
            void set_pbr_params(PbrParams params);
            inline const std::map<TextureType, std::shared_ptr<Texture>>& get_textures() const { return _texs; }
            inline const FragmentUniformBufferObject& get_fragment_uniform_data() const { return _frag_uniform_buf_obj; }
            inline PbrParams &get_pbr_params() { bump_version(); return _pbr_params; };

            inline void set_is_jitter(bool is_jitter) { 
                _frag_uniform_buf_obj.jitter_info.x = is_jitter ? 1.0 : 0.0; 
                bump_version();
            };
            inline bool is_jitter() const { 
                return _frag_uniform_buf_obj.jitter_info.x > 0.0; 
            };

            void set_environment_enabled(bool enabled);
            bool get_environment_enabled();

            inline void set_emissive_color(glm::vec4 emissive_color)
            {
                _frag_uniform_buf_obj.emissive_color = emissive_color;
                bump_version();
            }

            inline glm::vec4 get_emissive_color() const
            {
                return _frag_uniform_buf_obj.emissive_color;
            }

            bool load(const std::string &path);
             
            bool save(const std::string &path);


            Json::Value tojson();

            void loadjson(Json::Value& json,
                          const std::shared_ptr<const core::MaterialPackage>& package = nullptr);

        private:
            void compute_custom_layout_hash();
            std::vector<uint8_t> build_custom_param_data() const;
            bool load_shader_entry(
                const std::shared_ptr<const core::MaterialPackage>& package,
                const std::string& shader_key);

            std::map<TextureType, std::shared_ptr<Texture>> _texs;
            MaterialAbility _ability;
            PbrParams _pbr_params;

            MaterialShaderDesc _shader_desc;

            // [0][1][2] for color , [4] for strength
            // glm::vec4 _emissive_color;
            FragmentUniformBufferObject _frag_uniform_buf_obj;
            
        };

    }
}
