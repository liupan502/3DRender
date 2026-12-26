#include <gtest/gtest.h>

#include <scenegraph/components/material.h>
#include <scenegraph/geometry/gltf_node.h>
#include <utils/file_helper.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {

class GltfMaterialTest : public ::testing::Test {
protected:
    void SetUp() override {
        _previous_base_dir = zr::utils::FileHelper::assert_base_dir;
        _temp_dir = std::filesystem::temp_directory_path() / "zr_gltf_material_test";
        std::error_code ec;
        std::filesystem::remove_all(_temp_dir, ec);
        std::filesystem::create_directories(_temp_dir, ec);

        std::string buffer;
        const float positions[9] = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        buffer.append(reinterpret_cast<const char*>(positions), sizeof(positions));
        const uint16_t indices[3] = {0, 1, 2};
        buffer.append(reinterpret_cast<const char*>(indices), sizeof(indices));
        write_file("tri.bin", buffer);

        std::string base = _temp_dir.string();
        if (!base.empty() && base.back() != '/' && base.back() != '\\') {
            base += '/';
        }
        zr::utils::FileHelper::set_assert_base_dir(base);
    }

    void TearDown() override {
        zr::utils::FileHelper::set_assert_base_dir(_previous_base_dir);
        std::error_code ec;
        std::filesystem::remove_all(_temp_dir, ec);
    }

    void write_file(const std::string& name, const std::string& content) {
        std::ofstream out(_temp_dir / name, std::ios::binary | std::ios::trunc);
        out << content;
    }

    std::string make_gltf(const std::string& material) {
        const std::string material_field = material.empty()
            ? "" : ", \"material\": 0";
        const std::string materials = material.empty()
            ? "" : ", \"materials\": [" + material + "]";
        return std::string(R"JSON({
            "asset": {"version": "2.0"},
            "scene": 0,
            "scenes": [{"nodes": [0]}],
            "nodes": [{"name": "tri", "mesh": 0}],
            "meshes": [{"primitives": [{
                "attributes": {"POSITION": 0},
                "indices": 1)JSON" + material_field + R"JSON(}]}],
            "accessors": [
                {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
                 "min": [0, 0, 0], "max": [1, 1, 1]},
                {"bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR"}
            ],
            "bufferViews": [
                {"buffer": 0, "byteOffset": 0, "byteLength": 36},
                {"buffer": 0, "byteOffset": 36, "byteLength": 6}
            ],
            "buffers": [{"uri": "tri.bin", "byteLength": 42}]
        )JSON") + materials + "}";
    }

    int parse_cull_mode(const std::string& file_name, const std::string& material) {
        write_file(file_name, make_gltf(material));
        zr::sg::GltfNode model(file_name, "", "tri_model");
        if (!model.is_valid()) {
            ADD_FAILURE() << "failed to parse " << file_name << ": "
                          << model.get_error();
            return -1;
        }
        auto mesh_node = model.find_node("tri");
        if (!mesh_node) {
            ADD_FAILURE() << "parsed model has no tri node";
            return -1;
        }
        auto sg_material = mesh_node->get_component<zr::sg::Material>();
        if (!sg_material) {
            ADD_FAILURE() << "parsed mesh has no material";
            return -1;
        }
        return sg_material->get_cull_mode();
    }

    std::filesystem::path _temp_dir;
    std::string _previous_base_dir;
};

}  // namespace

TEST_F(GltfMaterialTest, SingleSidedMaterialCullsBackFaces) {
    EXPECT_EQ(parse_cull_mode("single.gltf", R"({"name": "outline"})"), 2);
}

TEST_F(GltfMaterialTest, DoubleSidedMaterialDisablesCulling) {
    EXPECT_EQ(parse_cull_mode(
        "double.gltf", R"({"name": "cloth", "doubleSided": true})"), 0);
}

TEST_F(GltfMaterialTest, MissingMaterialDefaultsToSingleSided) {
    EXPECT_EQ(parse_cull_mode("none.gltf", ""), 2);
}
