#pragma once
#include <Arduino.h>

// Дозування: перехід між грамами й обертами шнека.
//
//   • «грам на оберт» (cfg.gramsPerRev) — калібрування дозатора; його визначає вага
//     (feeder.cpp) або людина (зважила тестову порцію);
//   • порцію можна задати в обертах (cfg.portionTargetG = 0) або в грамах — тоді
//     оберти рахуються як грами / (грам на оберт) і перераховуються щоразу,
//     коли «грам на оберт» уточнюється, тож порція лишається ≈ тією, що просили.
enum DoseResult { DOSE_OK, DOSE_NEEDS_CAL, DOSE_OUT_OF_RANGE };

namespace Dosing {
  constexpr float MIN_REV = 0.1f;
  constexpr float MAX_REV = 50.0f;
  constexpr float MAX_PORTION_G = 300.0f;

  float gramsPerPortion();          // 0 = невідомо
  float minGrams();                 // межі дозатора в грамах (0 = невідомо)
  float maxGrams();

  void       setRevolutions(float revs);          // порція в обертах
  DoseResult setGrams(float grams);               // порція в грамах
  void       calibrateFromPortion(float grams);   // «поточна порція важить grams» → грам на оберт
  void       onGramsPerRevChanged();              // викликати після уточнення «грам на оберт»
}
