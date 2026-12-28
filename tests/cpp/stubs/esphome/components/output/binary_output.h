#pragma once
namespace esphome { namespace output {
struct BinaryOutput { bool on{false}; void turn_on() { on = true; } void turn_off() { on = false; } };
}}
