#pragma once
#include "M5Unified.h"

struct FakeKeyboard {
  struct State { std::vector<char> word; bool del = false, enter = false, fn = false; };
  State state;
  bool pressed = false, changed = false;
  bool isChange() const { return changed; }
  bool isPressed() const { return pressed; }
  State keysState() const { return state; }
};
namespace fake { inline std::deque<FakeKeyboard::State> keys; }   // one press per update()

struct FakeCardputer {
  FakeKeyboard Keyboard;
  void begin(FakeM5::Config, bool) {}
  void update() {
    const bool was = Keyboard.pressed;
    if (!was && !fake::keys.empty()) {
      Keyboard.state = fake::keys.front();
      fake::keys.pop_front();
      Keyboard.pressed = true;
    } else {
      Keyboard.state = {};
      Keyboard.pressed = false;
    }
    Keyboard.changed = Keyboard.pressed != was;
  }
};
inline FakeCardputer M5Cardputer;
