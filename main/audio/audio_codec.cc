#include "audio_codec.h"
#include "board.h"
#include "settings.h"

#include <esp_log.h>
#include <cstring>
#include <driver/i2s_common.h>

#define TAG "AudioCodec"

AudioCodec::AudioCodec() {
}

AudioCodec::~AudioCodec() {
}

void AudioCodec::OutputData(std::vector<int16_t>& data) {
    Write(data.data(), data.size());
}

bool AudioCodec::InputData(std::vector<int16_t>& data) {
    if (input_reference_ && input_channels_ >= 2) {
        // O I2S só devolve o mic. Ler mono e interleave com o canal R
        // sintetizado; passar data.size() ao Read leria o dobro do mic.
        const int frames = static_cast<int>(data.size() / input_channels_);
        if (frames <= 0) {
            return false;
        }
        mic_scratch_.resize(frames);
        int got = Read(mic_scratch_.data(), frames);
        if (got <= 0) {
            return false;
        }
        if (input_gain_ != 1.0f) {
            // Ganho fixo com saturação: controlado, ao contrário do AGC.
            for (int i = 0; i < got; ++i) {
                const int32_t v = static_cast<int32_t>(mic_scratch_[i] * input_gain_);
                mic_scratch_[i] = static_cast<int16_t>(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
            }
        }
        ref_scratch_.resize(got);
        FillReference(ref_scratch_.data(), got);
        for (int i = 0; i < got; ++i) {
            data[static_cast<size_t>(i) * input_channels_] = mic_scratch_[i];
            for (int c = 1; c < input_channels_; ++c) {
                data[static_cast<size_t>(i) * input_channels_ + c] = ref_scratch_[i];
            }
        }
        return true;
    }

    int samples = Read(data.data(), data.size());
    if (samples > 0) {
        return true;
    }
    return false;
}

void AudioCodec::EnableInputReference(bool enable) {
    input_reference_ = enable;
    input_channels_ = enable ? 2 : 1;
    ref_ring_.assign(kRefRingSamples, 0);
    ref_write_ = ref_read_ = 0;
    ref_started_ = false;
    ref_phase_ = 0;
    mic_scratch_.reserve(1024);
    ref_scratch_.reserve(1024);
    ESP_LOGI(TAG, "Input reference (software AEC) %s", enable ? "on" : "off");
}

void AudioCodec::PushReference(const int16_t* pcm, int samples) {
    if (!input_reference_ || pcm == nullptr || samples <= 0 || ref_ring_.empty()) {
        return;
    }
    const int in_rate = output_sample_rate_ > 0 ? output_sample_rate_ : 16000;
    std::lock_guard<std::mutex> lock(ref_mutex_);
    for (int i = 0; i < samples; ++i) {
        // Reamostragem por acumulador de fase (24 kHz -> 16 kHz dá 2 em cada 3).
        ref_phase_ += 16000;
        while (ref_phase_ >= in_rate) {
            ref_phase_ -= in_rate;
            ref_ring_[ref_write_] = pcm[i];
            ref_write_ = (ref_write_ + 1) % ref_ring_.size();
        }
    }
}

void AudioCodec::FillReference(int16_t* dst, int frames) {
    std::lock_guard<std::mutex> lock(ref_mutex_);
    const size_t n = ref_ring_.size();
    if (n == 0 || dst == nullptr) {
        for (int i = 0; i < frames; ++i) {
            if (dst != nullptr) dst[i] = 0;
        }
        return;
    }
    if (!ref_started_) {
        ref_read_ = (ref_write_ + n - (kRefDelaySamples % n)) % n;
        ref_started_ = true;
    }
    for (int i = 0; i < frames; ++i) {
        dst[i] = ref_ring_[ref_read_];
        ref_read_ = (ref_read_ + 1) % n;
    }
}

int16_t AudioCodec::NextReferenceSample() {
    std::lock_guard<std::mutex> lock(ref_mutex_);
    const size_t n = ref_ring_.size();
    if (n == 0) {
        return 0;
    }
    if (!ref_started_) {
        // Arranca atrasado em kRefDelaySamples: a referência tem de corresponder
        // ao que já saiu pela coluna, não ao que acabou de entrar na fila.
        ref_read_ = (ref_write_ + n - (kRefDelaySamples % n)) % n;
        ref_started_ = true;
    }
    int16_t v = ref_ring_[ref_read_];
    ref_read_ = (ref_read_ + 1) % n;
    return v;
}

void AudioCodec::Start() {
    Settings settings("audio", false);
    output_volume_ = settings.GetInt("output_volume", output_volume_);
    if (output_volume_ <= 0) {
        ESP_LOGW(TAG, "Output volume value (%d) is too small, setting to default (10)", output_volume_);
        output_volume_ = 10;
    }

    ESP_LOGI(TAG, "Audio codec started (volume %d)", output_volume_);
}

void AudioCodec::SetOutputVolume(int volume) {
    output_volume_ = volume;
    ESP_LOGI(TAG, "Set output volume to %d", output_volume_);
    
    Settings settings("audio", true);
    settings.SetInt("output_volume", output_volume_);
}

void AudioCodec::SetInputGain(float gain) {
    input_gain_ = gain;
    ESP_LOGI(TAG, "Set input gain to %.1f", input_gain_);
}

void AudioCodec::EnableInput(bool enable) {
    if (enable == input_enabled_) {
        return;
    }
    input_enabled_ = enable;
    ESP_LOGI(TAG, "Set input enable to %s", enable ? "true" : "false");
}

void AudioCodec::EnableOutput(bool enable) {
    if (enable == output_enabled_) {
        return;
    }
    output_enabled_ = enable;
    ESP_LOGI(TAG, "Set output enable to %s", enable ? "true" : "false");
}
