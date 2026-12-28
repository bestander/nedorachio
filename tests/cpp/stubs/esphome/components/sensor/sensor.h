#pragma once
namespace esphome { namespace sensor {
struct Sensor { float state{0}; float get_state() const { return state; } };
}}
