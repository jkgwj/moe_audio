#include "effect_chain.h"

void EffectChain::add_effect(std::unique_ptr<AudioEffect> effect) {
    if (effect) {
        effects_.push_back(std::move(effect));
    }
}

void EffectChain::remove_effect(int index) {
    if (index >= 0 && index < static_cast<int>(effects_.size())) {
        effects_.erase(effects_.begin() + index);
    }
}

void EffectChain::clear() {
    effects_.clear();
}

void EffectChain::remove_completed() {
    effects_.erase(
        std::remove_if(effects_.begin(), effects_.end(),
            [](const std::unique_ptr<AudioEffect>& e) {
                return e->is_done();
            }),
        effects_.end());
}

void EffectChain::process(float* buffer, int frames, int channels,
                          int sample_rate) {
    if (!enabled_ || !buffer || frames <= 0) return;

    for (auto& effect : effects_) {
        if (effect->is_enabled()) {
            effect->process(buffer, frames, channels, sample_rate);
        }
    }
}

void EffectChain::reset() {
    for (auto& effect : effects_) {
        effect->reset();
    }
}

void EffectChain::set_enabled(bool enabled) {
    enabled_ = enabled;
}

bool EffectChain::is_enabled() const {
    return enabled_;
}
