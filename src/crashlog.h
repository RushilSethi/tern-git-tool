#pragma once
#include <QString>

// Keeps a short log of the current run on this computer only, so that a crash
// can be explained afterwards. Nothing is sent anywhere.
namespace crashlog {
void start();          // from here on, Qt's messages and fatal signals are logged
QString lastCrash();   // the log of the previous run if it ended badly, else empty
}
