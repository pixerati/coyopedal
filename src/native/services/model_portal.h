#pragma once

// The maintenance captive portal for NAM model management (model_portal.cpp).
// Boards opt in with COYOPEDAL_MODEL_PORTAL=1; it is used on a maintenance
// boot when no remote_config.h provisions the station-mode service.
#ifndef COYOPEDAL_MODEL_PORTAL
#define COYOPEDAL_MODEL_PORTAL 0
#endif

#if COYOPEDAL_MODEL_PORTAL
// Brings up the open "CoyoPedal-XXXX" access point, a catch-all DNS responder
// and the model manager page on http://192.168.4.1. Idempotent.
bool coyopedal_model_portal_start();
#endif
