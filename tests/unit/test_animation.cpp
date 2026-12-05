#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include <scenegraph/node.h>
#include <scenegraph/components/animation/animation_manager.h>

using namespace zr::sg;

namespace {

void set_input_channel(AnimationChannel& channel, std::vector<float>& times) {
    channel.set_input_buf(reinterpret_cast<uint8_t*>(times.data()),
                          static_cast<uint32_t>(times.size() * sizeof(float)),
                          sizeof(float),
                          static_cast<uint32_t>(times.size()));
}

void set_output_channel(AnimationChannel& channel, std::vector<float>& values,
                        uint32_t components) {
    channel.set_output_buf(reinterpret_cast<uint8_t*>(values.data()),
                           static_cast<uint32_t>(values.size() * sizeof(float)),
                           components * sizeof(float),
                           static_cast<uint32_t>(values.size() / components));
}

std::shared_ptr<AnimationChannel> make_translation_channel(
    AnimationInterpolationType interpolation) {
    auto channel = std::make_shared<AnimationChannel>();
    channel->set_type(ANIMATION_CHANNEL_TYPE_TRANSLATION);
    channel->set_interpolation_type(interpolation);

    std::vector<float> times = {0.0f, 1.0f};
    std::vector<float> values = {0.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f};

    set_input_channel(*channel, times);
    set_output_channel(*channel, values, 3);
    return channel;
}

struct TimeProviderGuard {
    explicit TimeProviderGuard(Animation::TimeProvider provider) {
        Animation::set_time_provider(std::move(provider));
    }
    ~TimeProviderGuard() {
        Animation::set_time_provider(nullptr);
    }
};

float translation_x(const std::shared_ptr<Node>& node) {
    return node->get_component<Transform>()->get_translation().x;
}

}  // namespace

TEST(AnimationChannelTest, LinearInterpolationBlendsValues) {
    auto channel = make_translation_channel(ANIMATION_INTERPOLATION_TYPE_LINEAR);
    auto target = std::make_shared<Node>("target");

    channel->update(500, true, target.get());
    EXPECT_NEAR(translation_x(target), 5.0f, 1e-5f);
}

TEST(AnimationChannelTest, StepInterpolationHoldsPreviousKey) {
    auto channel = make_translation_channel(ANIMATION_INTERPOLATION_TYPE_STEP);
    auto node = std::make_shared<Node>("node");

    channel->update(700, true, node.get());
    EXPECT_NEAR(translation_x(node), 0.0f, 1e-5f);
}

TEST(AnimationChannelTest, ScaleChannelAppliesInterpolatedScale) {
    auto channel = std::make_shared<AnimationChannel>();
    channel->set_type(ANIMATION_CHANNEL_TYPE_SCALE);
    channel->set_interpolation_type(ANIMATION_INTERPOLATION_TYPE_LINEAR);

    static std::vector<float> times = {0.0f, 1.0f};
    static std::vector<float> values = {1.0f, 1.0f, 1.0f, 3.0f, 3.0f, 3.0f};
    set_input_channel(*channel, times);
    set_output_channel(*channel, values, 3);

    auto node = std::make_shared<Node>("node");
    channel->update(500, true, node.get());

    const glm::vec3 scale = node->get_component<Transform>()->get_scale();
    EXPECT_NEAR(scale.x, 2.0f, 1e-5f);
    EXPECT_NEAR(scale.y, 2.0f, 1e-5f);
    EXPECT_NEAR(scale.z, 2.0f, 1e-5f);
}

TEST(AnimationChannelTest, LoopedAnimationWrapsTime) {
    auto channel = make_translation_channel(ANIMATION_INTERPOLATION_TYPE_LINEAR);
    auto node = std::make_shared<Node>("node");

    channel->update(1500, true, node.get());
    EXPECT_NEAR(translation_x(node), 5.0f, 1e-5f);
    EXPECT_FALSE(channel->is_end());
}

TEST(AnimationChannelTest, NonLoopedAnimationClampsAndEnds) {
    auto channel = make_translation_channel(ANIMATION_INTERPOLATION_TYPE_LINEAR);
    auto node = std::make_shared<Node>("node");

    channel->update(2000, false, node.get());
    EXPECT_NEAR(translation_x(node), 10.0f, 1e-5f);
    EXPECT_TRUE(channel->is_end());
}

TEST(AnimationChannelTest, SingleKeyframeDoesNotProduceNaN) {
    auto channel = std::make_shared<AnimationChannel>();
    channel->set_type(ANIMATION_CHANNEL_TYPE_TRANSLATION);
    channel->set_interpolation_type(ANIMATION_INTERPOLATION_TYPE_LINEAR);

    static std::vector<float> times = {0.0f};
    static std::vector<float> values = {5.0f, 0.0f, 0.0f};
    set_input_channel(*channel, times);
    set_output_channel(*channel, values, 3);

    auto node = std::make_shared<Node>("node");
    channel->update(500, false, node.get());

    EXPECT_FLOAT_EQ(translation_x(node), 5.0f);
    EXPECT_FALSE(std::isnan(translation_x(node)));
    EXPECT_TRUE(channel->is_end());
}

TEST(AnimationChannelTest, OffsetShiftsSampledTime) {
    auto channel = std::make_shared<AnimationChannel>();
    channel->set_type(ANIMATION_CHANNEL_TYPE_TRANSLATION);
    channel->set_interpolation_type(ANIMATION_INTERPOLATION_TYPE_LINEAR);

    static std::vector<float> times = {0.0f, 0.5f, 1.0f};
    static std::vector<float> values = {0.0f, 0.0f, 0.0f,
                                        10.0f, 0.0f, 0.0f,
                                        20.0f, 0.0f, 0.0f};
    set_input_channel(*channel, times);
    set_output_channel(*channel, values, 3);
    channel->set_offset(1);

    auto node = std::make_shared<Node>("node");
    channel->update(0, true, node.get());
    EXPECT_NEAR(translation_x(node), 10.0f, 1e-5f);
}

TEST(AnimationTest, PlayAndPauseUseInjectedClock) {
    uint64_t now = 0;
    TimeProviderGuard guard([&now]() { return now; });

    auto node = std::make_shared<Node>("node");
    auto channel = make_translation_channel(ANIMATION_INTERPOLATION_TYPE_LINEAR);
    Animation animation("clip");
    animation.add_channel(channel);
    animation.set_is_looped(true);

    animation.play();
    EXPECT_EQ(animation.get_state(), Animation::ANIMATION_STATE_PLAYING);

    now = 500;
    animation.update(node.get());
    EXPECT_NEAR(translation_x(node), 5.0f, 1e-5f);

    animation.pause();
    now = 1000;
    animation.update(node.get());
    EXPECT_EQ(animation.get_state(), Animation::ANIMATION_STATE_PAUSING);
    EXPECT_NEAR(translation_x(node), 5.0f, 1e-5f);

    now = 1500;
    animation.update(node.get());
    EXPECT_NEAR(translation_x(node), 5.0f, 1e-5f);

    animation.stop();
    EXPECT_EQ(animation.get_state(), Animation::ANIMATION_STATE_DEFAULT);
    EXPECT_FALSE(channel->is_end());
}