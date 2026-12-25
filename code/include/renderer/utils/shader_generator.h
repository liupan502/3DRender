//
// Created by zhida.ji1 on 2022/9/14.
//

#pragma once

#include <string>
#include <memory>

namespace zr {
    namespace core {
        class PipelineFeature;
    }

    namespace utils {

        class ShaderGenerator {
        public:

            /// Compute a deterministic variant key string from a PipelineFeature.
            /// Matches tools/compile_material.py's variant_key() format:
            ///   lit{LIT}_sk{SKIN}_env{ENV}_vc{VC}
            static std::string compute_variant_key(const core::PipelineFeature& feature);

            /// Build the .spv path for a simple (non-variant) shader.
            static std::string get_simple_shader_path(const std::string& shader_name);
        };

    }
}
