//
// Created by zhida.ji1 on 2022/8/8.
//

#pragma once
#include <cstdint>
#include <memory>
#include <scenegraph/component.h>
#include <vector>

#include <rhi/rhi_resource.h>

namespace zr{
    namespace core{
        class RenderResourceRegistry;
    }
    namespace sg{

        enum TextureType {
            TEXTURE_TYPE_NONE = 0,
            TEXTURE_TYPE_DIFFUSE = 1,
            TEXTURE_TYPE_NORMAL = 2,
            TEXTURE_TYPE_EMISSIVE = 3,
            TEXTURE_TYPE_OCCLUSION = 4,
            TEXTURE_TYPE_MAX
        };

        enum TextureSamplerType {
            // TEXTURE_SAMPLER_TYPE_NONE = 0;
            TEXTURE_SAMPLER_1D = 0,
            TEXTURE_SAMPLER_2D = 1,
            TEXTURE_SAMPLER_3D = 2,
            TEXTURE_SAMPLER_CUBE = 3,
            TEXTURE_SAMPLER_1D_ARRAY = 4,
            TEXTURE_SAMPLER_2D_ARRAY = 5,
            TEXTURE_SAMPLER_CUBE_ARRAY = 6
        };

        class Texture {
        friend class core::RenderResourceRegistry;
        public:

            struct ImageDataInfo {
                int width{0};
                int height{0};
                int depth{0};
                int com{0};
                rhi::ColorFormat fmt{rhi::ColorFormat::R8G8B8A8_UNORM};
                unsigned char* ptr{nullptr};
                uint32_t data_len{0};
                uint32_t layer_idx{0};
                uint32_t mipmap_level{0};
                bool reused{false};
                bool stbi_allocated{false};
            };

            struct TextureContent{
                std::vector<ImageDataInfo> img_data_infos;
                uint32_t mipmap_level_count{1};
                uint32_t layer_count{1};
                rhi::ColorFormat fmt{rhi::ColorFormat::R8G8B8A8_UNORM};
                rhi::TextureType st{rhi::TextureType::Texture2D};
            };
        public:
            Texture();
            inline bool is_valid() const { return _valid; }
            /// Stable texture identity and content version for renderer registries.
            inline uint64_t object_id() const { return _object_id; }
            inline uint32_t content_version() const { return _content_version; }
            inline uint32_t active_index() const { return _active_idx; }
            /// Optional AssetManager identity for async/streamed textures.
            /// Zero preserves the existing synchronous texture path.
            inline uint64_t asset_id() const { return _asset_id; }
            inline void set_asset_id(uint64_t id) { _asset_id = id; }
            inline bool has_content() const { return !_tex_contents.empty(); }
            /// Read-only texture content used by the renderer resource registry.
            inline const std::vector<TextureContent>& contents() const { return _tex_contents; }
            virtual ~Texture();

        protected:
            void add_content(const std::string& path, uint16_t width, uint16_t height, uint16_t depth, rhi::ColorFormat fmt,
                rhi::TextureType st, uint8_t mipmap_level_count = 1);
            void add_content(const std::string& path, rhi::TextureType st, uint8_t mipmap_level_count = 1, rhi::ColorFormat fmt = rhi::ColorFormat::R8G8B8A8_SRGB);
            bool add_content_from_memory(const unsigned char* data, size_t data_len,
                rhi::TextureType st, uint8_t mipmap_level_count = 1,
                rhi::ColorFormat fmt = rhi::ColorFormat::R8G8B8A8_SRGB);
            void add_content(const std::vector<std::string>& mipmap_img_paths, rhi::TextureType st, rhi::ColorFormat fmt = rhi::ColorFormat::R8G8B8A8_SRGB);
            void add_hdr_content(const std::string& path, rhi::ColorFormat pixexl_fmt, rhi::ColorFormat tex_fmt, uint8_t mipmap_level_count = 1);
        protected:
            std::vector<TextureContent> _tex_contents;
            uint64_t _object_id{0};
            uint64_t _asset_id{0};
            uint32_t _active_idx{0};
            uint32_t _content_version{0};
            bool _valid{true};
        };

        class SingleLayerTexture : public Texture {
        public:
            // for 3d texture
            SingleLayerTexture(const std::string& img_path, uint16_t width, uint16_t height, uint16_t depth, rhi::ColorFormat fmt,
                rhi::TextureType st = rhi::TextureType::Texture2D, uint8_t mipmap_level_count = 1);

            // for common texture
            SingleLayerTexture(const std::string& img_path,
                rhi::TextureType st = rhi::TextureType::Texture2D,
                                uint8_t mipmap_level_count = 1);
            // for multi source mipmap texture
            SingleLayerTexture(const std::vector<std::string>& mipmap_img_paths, 
                rhi::TextureType st = rhi::TextureType::Texture2D);

            // for embedded image data (GLB buffer view, data URI, etc.)
            SingleLayerTexture(const unsigned char* data, size_t data_len,
                rhi::TextureType st = rhi::TextureType::Texture2D,
                uint8_t mipmap_level_count = 1,
                rhi::ColorFormat fmt = rhi::ColorFormat::R8G8B8A8_SRGB);

            SingleLayerTexture(int width, int height, int depth, rhi::ColorFormat fmt, rhi::TextureType st,
                    uint32_t layer_count, uint32_t mipmap_level_count, bool reused);

            void update_content(const unsigned char* data, uint32_t data_len, 
                            uint32_t layer, uint32_t mipmap_level, uint8_t com);        
        };

        class MultiLayerTexture : public Texture {
        public:
            MultiLayerTexture(const std::string& dir_path, const std::string& name_template,
                              uint32_t count, uint8_t mipmap_level_count = 1);
            void set_active_idx(uint32_t idx);
        };
    }
}




