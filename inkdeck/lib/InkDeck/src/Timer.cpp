#include "Timer.h"

#include <cstdio>

namespace inkdeck {

void Timer::toggleMode() {
  if (state_ != State::Idle) return;
  mode_ = mode_ == Mode::Countdown ? Mode::Stopwatch : Mode::Countdown;
}

void Timer::stepMinutes(const int direction) {
  if (state_ != State::Idle || mode_ != Mode::Countdown || direction == 0) return;
  if (direction > 0) {
    minutes_ += minutes_ < 10 ? 1 : 5;
    if (minutes_ > kMaxMinutes) minutes_ = kMaxMinutes;
  } else {
    minutes_ -= minutes_ <= 10 ? 1 : 5;
    if (minutes_ < kMinMinutes) minutes_ = kMinMinutes;
  }
}

uint32_t Timer::elapsedMs(const uint32_t nowMs) const {
  return state_ == State::Running ? bankedMs_ + (nowMs - startedMs_) : bankedMs_;
}

void Timer::startPause(const uint32_t nowMs) {
  switch (state_) {
    case State::Idle:
    case State::Paused:
      startedMs_ = nowMs;
      state_ = State::Running;
      break;
    case State::Running:
      bankedMs_ += nowMs - startedMs_;
      state_ = State::Paused;
      break;
    case State::Finished:
      reset();
      break;
  }
}

void Timer::reset() {
  state_ = State::Idle;
  bankedMs_ = 0;
}

bool Timer::tick(const uint32_t nowMs) {
  if (state_ != State::Running || mode_ != Mode::Countdown) return false;
  if (elapsedMs(nowMs) < minutes_ * 60000UL) return false;
  bankedMs_ = minutes_ * 60000UL;
  state_ = State::Finished;
  return true;
}

uint32_t Timer::displayMs(const uint32_t nowMs) const {
  const uint32_t elapsed = elapsedMs(nowMs);
  if (mode_ == Mode::Stopwatch) return elapsed;
  const uint32_t total = minutes_ * 60000UL;
  return elapsed >= total ? 0 : total - elapsed;
}

void Timer::format(const uint32_t ms, const bool roundUp, char* out, const size_t outLen) {
  // A countdown shows 25:00 for its whole first second, so round up.
  const uint32_t seconds = roundUp ? (ms + 999) / 1000 : ms / 1000;
  if (seconds >= 6000) {  // 100 minutes no longer fit MM:SS
    snprintf(out, outLen, "%lu:%02lu", static_cast<unsigned long>(seconds / 3600),
             static_cast<unsigned long>(seconds / 60 % 60));
  } else {
    snprintf(out, outLen, "%02lu:%02lu", static_cast<unsigned long>(seconds / 60),
             static_cast<unsigned long>(seconds % 60));
  }
}

void Timer::format(const uint32_t nowMs, char* out, const size_t outLen) const {
  format(displayMs(nowMs), mode_ == Mode::Countdown, out, outLen);
}

}  // namespace inkdeck
