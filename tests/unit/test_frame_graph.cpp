#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include <core/fg/frame_graph.h>
#include <core/fg/fg_render_pass.h>
#include <rhi/rhi_resource.h>

using namespace zr::core;

namespace {

rhi::AttachmentInfo attachment(const std::string& image_name) {
    rhi::AttachmentInfo info{};
    info.width = 64;
    info.height = 64;
    info.fmt = rhi::ColorFormat::R8G8B8A8_UNORM;
    info.img_name = image_name;
    return info;
}

int index_of(const std::vector<std::string>& order, const std::string& name) {
    auto it = std::find(order.begin(), order.end(), name);
    return it == order.end() ? -1 : static_cast<int>(it - order.begin());
}

}  // namespace

TEST(FrameGraphTest, LinearChainOrdersProducersBeforeConsumers) {
    FrameGraph graph;
    auto a = graph.add_pass("A");
    a->add_color_output("t1", attachment("img1"));

    auto b = graph.add_pass("B");
    b->add_color_output("t2", attachment("img2"));
    ASSERT_TRUE(b->add_color_input("t1"));

    ASSERT_TRUE(graph.bake_cpu());
    const auto& order = graph.get_ordered_passes();
    ASSERT_EQ(order.size(), 2u);
    EXPECT_NE(index_of(order, "A"), -1);
    EXPECT_LT(index_of(order, "A"), index_of(order, "B"));
}

TEST(FrameGraphTest, DiamondOrdersDependenciesCorrectly) {
    FrameGraph graph;
    auto a = graph.add_pass("A");
    a->add_color_output("t1", attachment("img1"));

    auto b = graph.add_pass("B");
    b->add_color_output("t2", attachment("img2"));
    ASSERT_TRUE(b->add_color_input("t1"));

    auto c = graph.add_pass("C");
    c->add_color_output("t3", attachment("img3"));
    ASSERT_TRUE(c->add_color_input("t1"));

    auto d = graph.add_pass("D");
    d->add_color_output("t4", attachment("img4"));
    ASSERT_TRUE(d->add_color_input("t2"));
    ASSERT_TRUE(d->add_color_input("t3"));

    ASSERT_TRUE(graph.bake_cpu());
    const auto& order = graph.get_ordered_passes();
    ASSERT_EQ(order.size(), 4u);

    const int a_idx = index_of(order, "A");
    const int b_idx = index_of(order, "B");
    const int c_idx = index_of(order, "C");
    const int d_idx = index_of(order, "D");
    EXPECT_LT(a_idx, b_idx);
    EXPECT_LT(a_idx, c_idx);
    EXPECT_LT(b_idx, d_idx);
    EXPECT_LT(c_idx, d_idx);
}

TEST(FrameGraphTest, CycleIsDetectedInsteadOfAsserting) {
    FrameGraph graph;
    auto a = graph.add_pass("A");
    a->add_color_output("t1", attachment("img1"));
    auto b = graph.add_pass("B");
    b->add_color_output("t2", attachment("img2"));

    ASSERT_TRUE(a->add_color_input("t2"));
    ASSERT_TRUE(b->add_color_input("t1"));

    EXPECT_FALSE(graph.bake_cpu());
    EXPECT_TRUE(graph.get_ordered_passes().empty());
}

TEST(FrameGraphTest, TextureLifetimesSpanFirstWriteToLastRead) {
    FrameGraph graph;
    auto a = graph.add_pass("A");
    a->add_color_output("t1", attachment("img1"));

    auto b = graph.add_pass("B");
    b->add_color_output("t2", attachment("img2"));
    ASSERT_TRUE(b->add_color_input("t1"));

    ASSERT_TRUE(graph.bake_cpu());
    const auto& order = graph.get_ordered_passes();

    auto t1 = graph.get_tex_res("t1");
    ASSERT_NE(t1, nullptr);
    EXPECT_EQ(t1->get_first_pass_idx(), index_of(order, "A"));
    EXPECT_EQ(t1->get_last_pass_idx(), index_of(order, "B"));

    auto t2 = graph.get_tex_res("t2");
    ASSERT_NE(t2, nullptr);
    EXPECT_EQ(t2->get_first_pass_idx(), index_of(order, "B"));
    EXPECT_EQ(t2->get_last_pass_idx(), index_of(order, "B"));
}

TEST(FrameGraphTest, ResetClearsGraphState) {
    FrameGraph graph;
    auto a = graph.add_pass("A");
    a->add_color_output("t1", attachment("img1"));
    ASSERT_TRUE(graph.bake_cpu());
    EXPECT_TRUE(graph.contains_tex_res("t1"));

    graph.reset();
    EXPECT_FALSE(graph.contains_tex_res("t1"));
    EXPECT_TRUE(graph.get_ordered_passes().empty());
}