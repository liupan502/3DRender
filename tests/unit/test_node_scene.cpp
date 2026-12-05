#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <scenegraph/node.h>
#include <scenegraph/scene.h>
#include <scenegraph/components/light.h>
#include <scenegraph/components/mesh.h>
#include <scenegraph/components/animation/animation_manager.h>

using namespace zr::sg;

namespace {

bool contains_name(const std::vector<std::shared_ptr<Node>>& nodes,
                   const std::string& name) {
    return std::any_of(nodes.begin(), nodes.end(),
                       [&](const std::shared_ptr<Node>& node) {
                           return node && node->get_name() == name;
                       });
}

}  // namespace

TEST(NodeSceneTest, ChildParentPointersAreConsistent) {
    auto parent = std::make_shared<Node>("parent");
    auto child = parent->add_child("child");

    ASSERT_EQ(parent->children().size(), 1u);
    EXPECT_EQ(child->parent(), parent.get());
    EXPECT_EQ(parent->parent(), nullptr);

    parent->remove_child(child);
    EXPECT_TRUE(parent->children().empty());
    EXPECT_EQ(child->parent(), nullptr);
}

TEST(NodeSceneTest, FindNodeSearchesRecursively) {
    auto root = std::make_shared<Node>("root");
    auto a = root->add_child("a");
    auto b = a->add_child("b");

    EXPECT_EQ(root->find_node("a"), a);
    EXPECT_EQ(root->find_node("b"), b);
    EXPECT_EQ(root->find_node("missing"), nullptr);
}

TEST(NodeSceneTest, VisibilityIsInheritedFromParents) {
    auto parent = std::make_shared<Node>("parent");
    auto child = parent->add_child("child");

    EXPECT_TRUE(child->is_visible());
    parent->set_is_visible(false);
    EXPECT_FALSE(child->is_visible());

    parent->set_is_visible(true);
    child->set_is_visible(false);
    EXPECT_FALSE(child->is_visible());
}

TEST(NodeSceneTest, SceneFlattensNodesIncludingRoot) {
    zr::sg::Scene scene;
    scene.add_node("a");
    scene.add_node("b");

    auto nodes = scene.get_nodes();
    EXPECT_GE(nodes.size(), 3u);
    EXPECT_TRUE(contains_name(nodes, "root"));
    EXPECT_TRUE(contains_name(nodes, "a"));
    EXPECT_TRUE(contains_name(nodes, "b"));
}

TEST(NodeSceneTest, SceneFiltersRenderableNodes) {
    zr::sg::Scene scene;
    auto plain = scene.add_node("plain");
    auto renderable = scene.add_node("renderable");
    renderable->add_component<StaticMesh>();

    auto nodes = scene.get_renderable_nodes();
    EXPECT_EQ(nodes.size(), 1u);
    if (!nodes.empty()) {
        EXPECT_EQ(nodes[0], renderable);
    }
    EXPECT_FALSE(plain->is_renderable());
}

TEST(NodeSceneTest, ContainsLightChecksComponentsRecursively) {
    auto parent = std::make_shared<Node>("parent");
    auto child = parent->add_child("child");
    child->add_component<DirectionalLight>();

    EXPECT_EQ(parent->get_component<DirectionalLight>(), nullptr);
    EXPECT_TRUE(parent->contains_light());
}

TEST(NodeSceneTest, RemoveNodeUpdatesSceneListing) {
    zr::sg::Scene scene;
    auto node = scene.add_node("temporary");
    EXPECT_TRUE(contains_name(scene.get_nodes(), "temporary"));

    scene.remove_node(node);
    EXPECT_FALSE(contains_name(scene.get_nodes(), "temporary"));
}

TEST(NodeSceneTest, AnimationKeysAggregateOverHierarchy) {
    auto parent = std::make_shared<Node>("parent");
    auto anim_mgr = parent->add_component<AnimationManager>();
    const uint32_t key = anim_mgr->add_animation(std::make_shared<Animation>("clip"));

    auto child = parent->add_child("child");
    auto child_mgr = child->add_component<AnimationManager>();
    child_mgr->add_animation(std::make_shared<Animation>("child_clip"));

    auto keys = parent->get_animation_keys();
    EXPECT_NE(std::find(keys.begin(), keys.end(), key), keys.end());
    EXPECT_FALSE(parent->get_animation(key).empty());
}