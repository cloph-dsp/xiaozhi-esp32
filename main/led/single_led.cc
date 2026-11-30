#include "single_led.h"
#include "application.h"
#include <esp_log.h> 
#include <cmath>

#define TAG "SingleLed"

#define DEFAULT_BRIGHTNESS 4
#define HIGH_BRIGHTNESS 16
#define LOW_BRIGHTNESS 2

#define BLINK_INFINITE -1


SingleLed::SingleLed(gpio_num_t gpio) {
    if (gpio == GPIO_NUM_NC) {
        ESP_LOGW(TAG, "SingleLed initialized with GPIO_NUM_NC, LED will not function");
        return;
    }

    led_strip_config_t strip_config = {};
    strip_config.strip_gpio_num = gpio;
    strip_config.max_leds = 1;
    strip_config.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;
    strip_config.led_model = LED_MODEL_WS2812;

    led_strip_rmt_config_t rmt_config = {};
    rmt_config.resolution_hz = 10 * 1000 * 1000; // 10MHz

    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &led_strip_));
    led_strip_clear(led_strip_);

    esp_timer_create_args_t blink_timer_args = {
        .callback = [](void *arg) {
            auto led = static_cast<SingleLed*>(arg);
            led->OnBlinkTimer();
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "blink_timer",
        .skip_unhandled_events = false,
    };
    ESP_ERROR_CHECK(esp_timer_create(&blink_timer_args, &blink_timer_));

    esp_timer_create_args_t breath_args = {
        .callback = [](void *arg) {
            auto led = static_cast<SingleLed*>(arg);
            led->OnBreathTimer();
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "breath_timer",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&breath_args, &breath_timer_));
}

SingleLed::~SingleLed() {
    if (blink_timer_ != nullptr) {
        esp_timer_stop(blink_timer_);
    }
    if (breath_timer_ != nullptr) {
        esp_timer_stop(breath_timer_);
    }
    if (led_strip_ != nullptr) {
        led_strip_del(led_strip_);
    }
}


void SingleLed::SetColor(uint8_t r, uint8_t g, uint8_t b) {
    r_ = r;
    g_ = g;
    b_ = b;
}

// Cor fixa ou a respirar. Os timers são parados FORA do mutex: o callback
// também o tranca e esp_timer_stop espera pelo callback — parar dentro do lock
// dá deadlock.
void SingleLed::SetPattern(uint8_t r, uint8_t g, uint8_t b, bool breathe, int period_ms) {
    if (led_strip_ == nullptr) {
        return;
    }
    esp_timer_stop(breath_timer_);
    esp_timer_stop(blink_timer_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        r_ = r;
        g_ = g;
        b_ = b;
        breathing_ = breathe;
        breath_period_ms_ = period_ms > 200 ? period_ms : 200;
        if (!breathe) {
            led_strip_set_pixel(led_strip_, 0, r_, g_, b_);
            led_strip_refresh(led_strip_);
        }
    }
    if (breathe) {
        breath_start_us_ = esp_timer_get_time();
        esp_timer_start_periodic(breath_timer_, 40 * 1000);  // 25 fps
    }
}

void SingleLed::OnBreathTimer() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!breathing_ || led_strip_ == nullptr) {
        return;
    }
    const float t = (esp_timer_get_time() - breath_start_us_) / 1000000.0f;
    const float periodo = breath_period_ms_ / 1000.0f;
    // 0.18..1.0: nunca apaga por completo, senão pisca em vez de respirar.
    const float k = 0.18f + 0.82f * (0.5f + 0.5f * sinf(6.2831853f * t / periodo));
    led_strip_set_pixel(led_strip_, 0, (uint8_t)(r_ * k), (uint8_t)(g_ * k), (uint8_t)(b_ * k));
    led_strip_refresh(led_strip_);
}

void SingleLed::TurnOn() {
    if (led_strip_ == nullptr) {
        return;
    }
    esp_timer_stop(blink_timer_);
    esp_timer_stop(breath_timer_);
    std::lock_guard<std::mutex> lock(mutex_);
    breathing_ = false;
    led_strip_set_pixel(led_strip_, 0, r_, g_, b_);
    led_strip_refresh(led_strip_);
}

void SingleLed::TurnOff() {
    if (led_strip_ == nullptr) {
        return;
    }
    esp_timer_stop(blink_timer_);
    esp_timer_stop(breath_timer_);
    std::lock_guard<std::mutex> lock(mutex_);
    breathing_ = false;
    led_strip_clear(led_strip_);
}

void SingleLed::BlinkOnce() {
    Blink(1, 100);
}

void SingleLed::Blink(int times, int interval_ms) {
    StartBlinkTask(times, interval_ms);
}

void SingleLed::StartContinuousBlink(int interval_ms) {
    StartBlinkTask(BLINK_INFINITE, interval_ms);
}

void SingleLed::StartBlinkTask(int times, int interval_ms) {
    if (led_strip_ == nullptr) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    esp_timer_stop(blink_timer_);
    
    blink_counter_ = times * 2;
    blink_interval_ms_ = interval_ms;
    esp_timer_start_periodic(blink_timer_, interval_ms * 1000);
}

void SingleLed::OnBlinkTimer() {
    std::lock_guard<std::mutex> lock(mutex_);
    blink_counter_--;
    if (blink_counter_ & 1) {
        led_strip_set_pixel(led_strip_, 0, r_, g_, b_);
        led_strip_refresh(led_strip_);
    } else {
        led_strip_clear(led_strip_);

        if (blink_counter_ == 0) {
            esp_timer_stop(blink_timer_);
        }
    }
}


void SingleLed::OnStateChanged() {
    auto& app = Application::GetInstance();
    auto device_state = app.GetDeviceState();
    switch (device_state) {
        case kDeviceStateStarting:
            SetColor(0, 0, DEFAULT_BRIGHTNESS);
            StartContinuousBlink(100);
            break;
        case kDeviceStateWifiConfiguring:
            SetColor(0, 0, DEFAULT_BRIGHTNESS);
            StartContinuousBlink(500);
            break;
        case kDeviceStateIdle:
            if (app.IsThinking()) {
                // Âmbar a respirar: ouviu, está a trabalhar, ainda não respondeu.
                SetPattern(72, 26, 0, true, 1600);
            } else {
                TurnOff();
            }
            break;
        case kDeviceStateConnecting:
            SetColor(0, 0, DEFAULT_BRIGHTNESS);
            TurnOn();
            break;
        case kDeviceStateListening:
        case kDeviceStateAudioTesting:
            // Azul a respirar enquanto ouve; mais vivo enquanto há voz.
            if (app.IsVoiceDetected()) {
                SetPattern(0, 0, 64, true, 1400);
            } else {
                SetPattern(0, 0, 24, true, 2600);
            }
            break;
        case kDeviceStateSpeaking:
        case kDeviceStateNotifying:
            // Verde fixo: está a falar.
            SetPattern(0, 24, 0, false);
            break;
        case kDeviceStateUpgrading:
            SetColor(0, DEFAULT_BRIGHTNESS, 0);
            StartContinuousBlink(100);
            break;
        case kDeviceStateActivating:
            SetColor(0, DEFAULT_BRIGHTNESS, 0);
            StartContinuousBlink(500);
            break;
        default:
            ESP_LOGW(TAG, "Unknown led strip event: %d", device_state);
            return;
    }
}
