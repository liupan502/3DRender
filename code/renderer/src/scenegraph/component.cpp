//
// Created by root on 2022/8/8.
//

#include <scenegraph/component.h>

namespace zr {
namespace sg {

namespace {
uint64_t next_component_object_id = 1;
}

Component::Component(Node* node, const std::string& name)
    : _name(name), _node(node), _object_id(next_component_object_id++) {}

Component::Component(const Component& other)
    : _has_uploaded(other._has_uploaded),
      _name(other._name),
      _node(other._node),
      _object_id(next_component_object_id++),
      _version(other._version) {}

} // namespace sg
} // namespace zr
