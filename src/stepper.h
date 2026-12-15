#pragma once

void stepperInit();

bool stepperStart(float revolutions);
void stepperTick();

bool stepperBusy();
bool stepperFinished();
bool stepperResult();