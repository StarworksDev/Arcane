#pragma once
#include <Arcane/Core/ModuleApi.hpp>

#if defined(ARC_MONOLITHIC) || defined(ARC_TEXT_STATIC)
    #define ARC_TEXT_API
#elif defined(ARC_TEXT_EXPORTS)
    #define ARC_TEXT_API ARC_DLL_EXPORT
#else
    #define ARC_TEXT_API ARC_DLL_IMPORT
#endif
