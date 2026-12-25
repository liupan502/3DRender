//
// Created by zhida.ji1 on 2022/8/8.
//

#pragma once

#include <cstdint>
#include <string>
#include <typeindex>
#include <memory>
namespace zr{
    namespace core{
        class Device;
    }
    namespace sg{

        class Node;

        class Component {

        friend class Node;
        public:
            Component(Node* node, const std::string& name = "");
            Component(Component&& other) noexcept = default;
            Component(const Component& other);
            virtual std::type_index get_type() const = 0;
            virtual ~Component() = default;

            inline const std::string& name() const { return _name;};
            inline Node* get_node() {return _node;};
            inline void set_node(Node* node) { _node = node; };
            virtual void upload_data() {};
            virtual void update() {};

            /// Stable per-instance identity for renderer-side resource registries.
            inline uint64_t object_id() const { return _object_id; }
            /// Monotonically increasing content version, bumped by mutators.
            inline uint32_t content_version() const { return _version; }
        protected:
            inline void bump_version() { ++_version; }
            bool _has_uploaded{false};
        private:
            std::string _name;
            Node* _node{nullptr};
            uint64_t _object_id{0};
            uint32_t _version{0};

        };
    }
}

