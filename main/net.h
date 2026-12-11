#pragma once
#include <string>
// Starts the hotspot and, when one is known, joins the home network (net.cpp). false: no Wi-Fi this time.
bool net_start();
// Saves MultiDeck's own home-network setting and joins it ("" = hotspot only).
void net_set_home(const std::string& ssid, const std::string& pass);
// The web server (web.cpp).
void web_start();
