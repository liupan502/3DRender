//
// Created by zhida.ji1 on 2022/10/31.
//

#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include "../../component.h"
#include "animation_channel.h"
namespace zr {
    namespace sg{
        class Animation{

        public:
            enum AnimationState{
                ANIMATION_STATE_NONE,
                ANIMATION_STATE_DEFAULT,
                ANIMATION_STATE_PAUSING,
                ANIMATION_STATE_PLAYING,
                ANIMATION_STATE_MAX
            };
        public:
            Animation(std::string name) : _name(name), _state(ANIMATION_STATE_DEFAULT),
                _begin_ts(0), _pre_ts(0), _is_looped(false){};

            Animation(const Animation& animation);    
            inline void add_channel(std::shared_ptr<AnimationChannel> channel) { _channels.emplace_back(channel); };
            inline void set_is_looped(bool is_looped) { _is_looped = is_looped;};
            inline bool get_is_looped() const { return _is_looped; };
            inline AnimationState get_state() const { return _state;};
            inline const std::string& get_name() const { return _name; };
            void update(Node* node);
            void play(uint32_t start_frame = 0);
            void pause();
            void stop();

            /// Overrides the wall-clock used for playback timing (tests can
            /// inject a deterministic clock). Pass an empty function to reset.
            using TimeProvider = std::function<uint64_t()>;
            static void set_time_provider(TimeProvider provider);

        private:
            virtual void update_when_pausing();
            virtual void update_when_playing(Node* node);
            float get_sec();
            static uint64_t now_ms();
        private:
            static TimeProvider _time_provider;
            std::vector<std::shared_ptr<AnimationChannel>> _channels;
            std::string _name;
            AnimationState _state;
            uint64_t _begin_ts;
            uint64_t  _pre_ts;
            bool _is_looped;
        };

        class AnimationManager : public Component{
        public:
            AnimationManager(Node* node, const std::string& name = "") : Component(node, name) {};
            AnimationManager(std::shared_ptr<AnimationManager> src, Node* node);
            void add_animation(uint32_t key, std::shared_ptr<Animation> animation);
            uint32_t add_animation(std::shared_ptr<Animation> animation);
            std::shared_ptr<Animation> get_animation(uint32_t key);
            virtual std::type_index get_type() const override { return std::type_index(typeid(AnimationManager)); };

            virtual void update() override;

            inline const std::map<uint32_t, std::shared_ptr<Animation>>& get_animations() const { return _animation_map; };
        private:
            std::map<uint32_t, std::shared_ptr<Animation>> _animation_map;
            uint32_t _next_key{0};
        };
    };
}