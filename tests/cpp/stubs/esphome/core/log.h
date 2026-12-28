#pragma once
template<typename... A> inline void stub_log(A &&...) {}
#define ESP_LOGD(...) stub_log(__VA_ARGS__)
#define ESP_LOGI(...) stub_log(__VA_ARGS__)
#define ESP_LOGW(...) stub_log(__VA_ARGS__)
