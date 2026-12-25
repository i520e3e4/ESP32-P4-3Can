#pragma once
#include <Arduino.h>
#include <deque>
#include <vector>
using gpio_num_t=int;
using twai_handle_t=int*;
constexpr int ESP_OK=0, TWAI_MODE_NORMAL=0, TWAI_MODE_LISTEN_ONLY=1;
enum {TWAI_STATE_BUS_OFF, TWAI_STATE_STOPPED, TWAI_STATE_RUNNING};
struct twai_general_config_t { int controller_id,tx_queue_len,rx_queue_len,mode; };
struct twai_timing_config_t {};
struct twai_filter_config_t {};
struct twai_status_info_t { int state; };
struct twai_message_t {
  bool extd,rtr,ss;
  uint8_t data_length_code;
  uint32_t identifier;
  uint8_t data[8];
};
struct Port {
  int number,mode,state=TWAI_STATE_RUNNING;
  std::deque<twai_message_t> rx;
  std::vector<twai_message_t> tx;
};
inline Port ports[3];
inline twai_general_config_t TWAI_GENERAL_CONFIG_DEFAULT(int,int,int mode) {return {0,0,0,mode};}
inline twai_timing_config_t TWAI_TIMING_CONFIG_500KBITS() {return {};}
inline twai_filter_config_t TWAI_FILTER_CONFIG_ACCEPT_ALL() {return {};}
inline int twai_driver_install_v2(twai_general_config_t* cfg,twai_timing_config_t*,twai_filter_config_t*,twai_handle_t* handle) {
  auto& p=ports[cfg->controller_id];
  p.number=cfg->controller_id;p.mode=cfg->mode;
  *handle=&p.number;
  return ESP_OK;
}
inline int twai_start_v2(twai_handle_t h) {ports[*h].state=TWAI_STATE_RUNNING;return ESP_OK;}
inline int twai_receive_v2(twai_handle_t h,twai_message_t* m,int) {
  auto& rx=ports[*h].rx;
  if (rx.empty()) return -1;
  *m=rx.front();rx.pop_front();return ESP_OK;
}
inline int twai_transmit_v2(twai_handle_t h,const twai_message_t* m,int) {
  ports[*h].tx.push_back(*m);return ESP_OK;
}
inline int twai_get_status_info_v2(twai_handle_t h,twai_status_info_t* st) {st->state=ports[*h].state;return ESP_OK;}
inline int twai_initiate_recovery_v2(twai_handle_t) {return ESP_OK;}
