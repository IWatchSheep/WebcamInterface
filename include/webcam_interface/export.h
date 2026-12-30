#pragma once

#if defined(_WIN32) && !defined(WEBCAM_INTERFACE_STATIC)
#  if defined(WEBCAM_INTERFACE_EXPORTS)
#    define WC_API __declspec(dllexport)
#  else
#    define WC_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && defined(WEBCAM_INTERFACE_EXPORTS)
#  define WC_API __attribute__((visibility("default")))
#else
#  define WC_API
#endif

#if defined(_WIN32)
#  define WC_CALL __cdecl
#else
#  define WC_CALL
#endif
