#include "stepper.h"
#include "config.h"
#include <AccelStepper.h>

static AccelStepper stepper(AccelStepper::DRIVER, STEPPER_STEP, STEPPER_DIR);

static const long STEPS_PER_REV = (long)FULL_STEPS_PER_REV * MICROSTEPS;

static bool busy = false;
static bool finished = false;
static bool result = false;
static uint32_t startMs = 0;
static uint32_t timeoutMs = 0;

void stepperInit() {
  pinMode(STEPPER_EN, OUTPUT);
  digitalWrite(STEPPER_EN, HIGH);

  stepper.setMaxSpeed(STEPPER_MAX_SPEED);
  stepper.setAcceleration(STEPPER_ACCEL);
}

bool stepperStart(float revolutions) {
  if (busy) return false;

  long steps = (long)(revolutions * STEPS_PER_REV);
  if (steps <= 0) return false;

  timeoutMs =
      (uint32_t)(steps / (STEPPER_MAX_SPEED * 0.5f) * 1000.0f) + 3000;

  digitalWrite(STEPPER_EN, LOW);
  delay(5);

  stepper.setCurrentPosition(0);
  stepper.moveTo(steps);

  startMs = millis();
  busy = true;
  finished = false;
  result = false;

  return true;
}

void stepperTick() {
  if (!busy) return;

  stepper.run();

  if (stepper.distanceToGo() == 0) {
    digitalWrite(STEPPER_EN, HIGH);

    busy = false;
    finished = true;
    result = true;
    return;
  }

  if (millis() - startMs > timeoutMs) {
    digitalWrite(STEPPER_EN, HIGH);

    stepper.stop();
    busy = false;
    finished = true;
    result = false;
  }
}

bool stepperBusy() {
  return busy;
}

bool stepperFinished() {
  return finished;
}

bool stepperResult() {
  if (!finished) return false;

  bool r = result;
  finished = false;
  return r;
}