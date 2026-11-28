#ifndef _AUDIO_CODEC_H
#define _AUDIO_CODEC_H

#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <driver/i2s_std.h>
#include <esp_idf_version.h>

#include <vector>
#include <string>
#include <functional>

#include "board.h"

#define AUDIO_CODEC_DMA_DESC_NUM 6
#define AUDIO_CODEC_DMA_FRAME_NUM 240

// ESP-IDF 6 removed i2s_port_t and changed i2s_chan_config_t::id to an integer.
// Keep numeric I2S controller IDs usable on targets where IDF 5 does not expose
// every value through the target-specific i2s_port_t enum (for example ESP32-C3).
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
#define XIAOZHI_I2S_PORT(port) (port)
#else
#define XIAOZHI_I2S_PORT(port) static_cast<i2s_port_t>(port)
#endif

class AudioCodec {
public:
    AudioCodec();
    virtual ~AudioCodec();
    
    virtual void SetOutputVolume(int volume);
    virtual void SetInputGain(float gain);
    virtual void EnableInput(bool enable);
    virtual void EnableOutput(bool enable);

    virtual void OutputData(std::vector<int16_t>& data);
    virtual bool InputData(std::vector<int16_t>& data);
    virtual void Start();

    // Referência de playback para AEC por software. Boards sem caminho de
    // referência por hardware (codec I2S simplex: um I2S para o mic, outro para
    // o amp) podem na mesma alimentar o AEC do ESP-SR com o sinal que estão a
    // tocar — nós geramo-lo, por isso sabe-se exactamente qual é.
    // Chamar com o PCM já na taxa de saída do codec (output_sample_rate()).
    void PushReference(const int16_t* pcm, int samples);
    void EnableInputReference(bool enable);

    inline bool duplex() const { return duplex_; }
    inline bool input_reference() const { return input_reference_; }
    inline int input_sample_rate() const { return input_sample_rate_; }
    inline int output_sample_rate() const { return output_sample_rate_; }
    inline int input_channels() const { return input_channels_; }
    inline int output_channels() const { return output_channels_; }
    inline int output_volume() const { return output_volume_; }
    inline float input_gain() const { return input_gain_; }
    inline bool input_enabled() const { return input_enabled_; }
    inline bool output_enabled() const { return output_enabled_; }

protected:
    i2s_chan_handle_t tx_handle_ = nullptr;
    i2s_chan_handle_t rx_handle_ = nullptr;

    bool duplex_ = false;
    bool input_reference_ = false;
    bool input_enabled_ = false;
    bool output_enabled_ = false;
    int input_sample_rate_ = 0;
    int output_sample_rate_ = 0;
    int input_channels_ = 1;
    int output_channels_ = 1;
    int output_volume_ = 70;
    // Ganho de software no mic (multiplicador, 1.0 = sem ganho). O INMP441 não
    // tem ganho de hardware acessível e o AGC do AFE saturava o sinal.
    float input_gain_ = 1.0f;

    virtual int Read(int16_t* dest, int samples) = 0;
    virtual int Write(const int16_t* data, int samples) = 0;

private:
    // Ring buffer da referência, já reamostrado para 16 kHz (taxa do AFE).
    static constexpr size_t kRefRingSamples = 16000;   // 1 s
    // Atraso da referência em relação ao mic. Compensa o DMA do I2S e os
    // buffers de saída; afinar com o `aec_filter_length` do AFE.
    static constexpr size_t kRefDelaySamples = 480;    // 30 ms a 16 kHz
    std::vector<int16_t> ref_ring_;
    size_t ref_write_ = 0;
    size_t ref_read_ = 0;
    bool ref_started_ = false;
    int ref_phase_ = 0;
    std::mutex ref_mutex_;
    std::vector<int16_t> mic_scratch_;
    std::vector<int16_t> ref_scratch_;
    int16_t NextReferenceSample();
    // Enche um bloco de referência com um único lock, em vez de um lock por
    // amostra (eram 16 000 por segundo no caminho do AEC).
    void FillReference(int16_t* dst, int frames);
};

#endif // _AUDIO_CODEC_H
