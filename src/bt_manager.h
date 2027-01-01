#pragma once

#include "config.h"

void bt_init();
void bt_loop();

void bt_start_discovery();
bool bt_connect_device(int idx);
bool bt_reconnect_saved();

void bt_set_volume(int volPct);
int  bt_get_volume();

BtConnState bt_get_state();
bool bt_is_discovering();
bool bt_has_saved_device();
String bt_get_saved_name();
const uint8_t* bt_get_saved_addr();
std::vector<BtDevice> bt_get_devices_copy();

bool bt_consume_list_dirty();
bool bt_consume_state_dirty();
uint32_t bt_get_callbacks_count();