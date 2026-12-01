#pragma once

// Include ESPHome headers first, then undef Arduino macros that conflict
// with rtl_433_ESP's internal use of the same names.
#include "esphome/core/component.h"
#include "esphome/core/automation.h"
#include "esphome/core/log.h"
#include "esphome/components/json/json_util.h"
#include "rtl433_listener.h"

#include <string>
#include <vector>
#include <cstdio>

#undef yield
#undef millis
#undef micros
#undef delay
#undef delayMicroseconds

#include <rtl_433_ESP.h>

namespace esphome {
namespace rtl433 {

static const char *const TAG = "rtl433";

class Rtl433Component;

class Rtl433MessageTrigger : public Trigger<std::string> {
 public:
  explicit Rtl433MessageTrigger(Rtl433Component *parent);
};

class Rtl433Component : public Component {
 public:
  Rtl433Component() { instance_ = this; }

  void setup() override {
    rf_.initReceiver(RF_MODULE_RECEIVER_GPIO, RF_MODULE_FREQUENCY);
    rf_.setCallback(Rtl433Component::callback_, buffer_, sizeof(buffer_));

    // Register the raw pulse callback provided by rtl_433_ESP.
    rf_.setRawPulsesCallback(Rtl433Component::raw_callback_);

    // Apply runtime-settable options after the receiver is initialised.
    rf_.setRSSIThreshold(rssi_threshold_delta_);

    rf_.enableReceiver();

    ESP_LOGI(TAG, "CC1101 receiver started on GPIO %d @ %.2f MHz",
             RF_MODULE_RECEIVER_GPIO, (double) RF_MODULE_FREQUENCY);
    ESP_LOGI(TAG, "Raw pulse logging enabled");
  }

  void loop() override { rf_.loop(); }

  // Initialise early so the radio hardware is ready before other components
  // (e.g. sensors) that might depend on decoded messages.
  float get_setup_priority() const override {
    return setup_priority::HARDWARE;
  }

  void add_on_message_trigger(Rtl433MessageTrigger *trigger) {
    triggers_.push_back(trigger);
  }

  void register_listener(Rtl433Listener *listener) {
    listeners_.push_back(listener);
  }

  // Runtime-settable option setters (called by generated code).
  void set_rssi_threshold_delta(int v) { rssi_threshold_delta_ = v; }

 private:
  rtl_433_ESP rf_;
  char buffer_[512];
  std::vector<Rtl433MessageTrigger *> triggers_;
  std::vector<Rtl433Listener *> listeners_;

  // Runtime-settable config: RSSI threshold delta (default matches upstream).
  int rssi_threshold_delta_{9};

  static Rtl433Component *instance_;

  static void callback_(char *msg) {
    if (instance_ != nullptr)
      instance_->dispatch_(msg);
  }

  // The library calls this from its decoder task for every captured signal.
  // The pulse/gap pointers are valid only for the duration of this callback,
  // so all data is logged immediately and no pointers are retained.
  static void raw_callback_(const int *pulse_us,
                            const int *gap_us,
                            unsigned int num_pulses,
                            unsigned long duration_us,
                            int rssi) {
    if (instance_ != nullptr) {
      instance_->log_raw_signal_(pulse_us, gap_us, num_pulses,
                                 duration_us, rssi);
    }
  }

  void log_raw_signal_(const int *pulse_us,
                       const int *gap_us,
                       unsigned int num_pulses,
                       unsigned long duration_us,
                       int rssi) {
    ESP_LOGI(TAG,
             "RAW SIGNAL: duration=%lu us | pulses=%u | RSSI=%d dBm",
             duration_us, num_pulses, rssi);

    // Keep each log entry short enough to remain readable.
    constexpr unsigned int BLOCK_SIZE = 20;

    for (unsigned int start = 0; start < num_pulses; start += BLOCK_SIZE) {
      std::string line;
      const unsigned int end =
          (start + BLOCK_SIZE < num_pulses) ? start + BLOCK_SIZE : num_pulses;

      for (unsigned int i = start; i < end; i++) {
        char entry[40];
        const int pulse = pulse_us != nullptr ? pulse_us[i] : 0;
        const int gap = gap_us != nullptr ? gap_us[i] : 0;

        snprintf(entry, sizeof(entry), "%u:%d/%d ", i, pulse, gap);
        line += entry;
      }

      ESP_LOGI(TAG, "RAW [%u-%u]: %s", start, end - 1, line.c_str());
    }
  }

  void dispatch_(char *msg) {
    ESP_LOGD(TAG, "Received: %s", msg);
    std::string s(msg);

    for (auto *t : triggers_)
      t->trigger(s);

    // Parse JSON once and notify all registered listeners.
    if (!listeners_.empty()) {
      json::parse_json(s, [this](JsonObject root) -> bool {
        for (auto *l : listeners_)
          l->on_message(root);
        return true;
      });
    }
  }
};

// Inline: safe in a header-only component (avoids ODR issues).
inline Rtl433Component *Rtl433Component::instance_ = nullptr;

// Trigger constructor — registers itself with the parent component.
inline Rtl433MessageTrigger::Rtl433MessageTrigger(Rtl433Component *parent) {
  parent->add_on_message_trigger(this);
}

}  // namespace rtl433
}  // namespace esphome
