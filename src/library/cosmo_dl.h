/*
Copyright (c) 2026 The lean4-cosmo contributors. All rights reserved.
Released under Apache 2.0 license as described in the file LICENSE.
*/
#pragma once
#ifdef __COSMOPOLITAN__
#include <dlfcn.h> // RTLD_*

extern "C" void * lean_cosmo_dlopen(char const * path);
extern "C" void * lean_cosmo_dlsym(void * handle, char const * name);
extern "C" char const * lean_cosmo_dlerror();

/* A Cosmopolitan executable is static and cannot bind host shared libraries to itself. These replace the
   `dlfcn.h` functions for code in namespace `lean`; see `cosmo_dl.cpp`. */
namespace lean {
inline void * dlopen(char const * path, int /* flags */) { return lean_cosmo_dlopen(path); }
inline void * dlsym(void * handle, char const * name) { return lean_cosmo_dlsym(handle, name); }
inline char const * dlerror() { return lean_cosmo_dlerror(); }
/* Plugins stay loaded: compiled code may still refer to them. */
inline int dlclose(void * /* handle */) { return 0; }
}
#endif
