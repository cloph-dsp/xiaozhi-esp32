#ifndef _SINGLE_LED_H_
#define _SINGLE_LED_H_

#include "led.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <driver/gpio.h>
#include <led_strip.h>
#include <esp_timer.h>
#include <atomic>
#include <mutex>

class SingleLed : public Led {
public:
    SingleLed(gpio_num_t gpio);
    virtual ~SingleLed();

    void OnStateChanged() override;

    // Públicos para o board poder apagar/acender o LED fora de uma transição de
    // estado (ex.: modo dormir, que não muda de estado).
    void TurnOn();
    void TurnOff();
    void SetColor(uint8_t r, uint8_t g, uint8_t b);
    // Cor fixa ou a "respirar" (brilho a subir e descer). Usado para dar a cada
    // estado uma cor própria sem bloquear: âmbar a pensar, azul a ouvir.
    void SetPattern(uint8_t r, uint8_t g, uint8_t b, bool breathe, int period_ms = 2400);
    void SetOn(bool on) override { if (on) TurnOn(); else TurnOff(); }

private:
    std::mutex mutex_;
    TaskHandle_t blink_task_ = nullptr;
    led_strip_handle_t led_strip_ = nullptr;
    uint8_t r_ = 0, g_ = 0, b_ = 0;
    int blink_counter_ = 0;
    int blink_interval_ms_ = 0;
    esp_timer_handle_t blink_timer_ = nullptr;
    esp_timer_handle_t breath_timer_ = nullptr;
    bool breathing_ = false;
    int breath_period_ms_ = 2400;
    int64_t breath_start_us_ = 0;

    void OnBreathTimer();

    void StartBlinkTask(int times, int interval_ms);
    void OnBlinkTimer();

    void BlinkOnce();
    void Blink(int times, int interval_ms);
    void StartContinuousBlink(int interval_ms);
};

#endif // _SINGLE_LED_H_
