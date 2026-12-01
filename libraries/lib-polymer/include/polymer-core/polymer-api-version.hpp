#pragma once

#ifndef polymer_api_version_hpp
#define polymer_api_version_hpp

// The API version clients build against. Bump it in every commit that breaks a client
// (renamed or removed types, changed signatures or behavior a client relies on), and
// land that commit together with the matching client change. Additive changes keep it.
// plotter-2024 checks it at configure time (CMakeLists.txt parses the #define below)
// and at compile time (static_assert in src/main.cpp).
#define POLYMER_API_VERSION 1

#endif // end polymer_api_version_hpp
