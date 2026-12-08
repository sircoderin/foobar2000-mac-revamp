#pragma once

#import <Cocoa/Cocoa.h>
#include "../fb2k_sdk.h"

@class PlayerBarController;

void PlayerBarCallbackManager_registerController(PlayerBarController* controller);
void PlayerBarCallbackManager_unregisterController(PlayerBarController* controller);

// Snapshot of the live controllers (main thread).
NSArray<PlayerBarController *> *PlayerBarCallbackManager_controllers(void);
