/*****************************************************************************
 *  mta_port — Compatibilité Clang/GCC/Android NDK pour Client/sdk/game/CGame.h
 *  Permet d'inclure l'en-tête officiel upstream/mtasa-blue/Client/sdk/game/CGame.h
 *  sans modifier le sous-module amont (licence GNU GPLv3).
 *****************************************************************************/
#pragma once

#include <SharedUtil.h>

#if !defined(_MSC_VER) && !defined(__declspec)
    #define MTA_PORT_DEFINED_DECLSPEC 1
    #define __declspec(x)
#endif

#include <game/CGame.h>

#if defined(MTA_PORT_DEFINED_DECLSPEC)
    #undef __declspec
    #undef MTA_PORT_DEFINED_DECLSPEC
#endif
