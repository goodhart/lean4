/*
Copyright (c) 2026 The lean4-cosmo contributors. All rights reserved.
Released under Apache 2.0 license as described in the file LICENSE.

Symbol lookup and plugin loading for Lean built with Cosmopolitan Libc.

A Cosmopolitan executable is static, so it has no dynamic symbol table for the interpreter's `dlsym(RTLD_DEFAULT, ..)`,
and the host's dynamic linker cannot see it. Two generated files stand in for that:

* `lean_cosmo_symtab` is a sorted name -> address table that is linked into the executable.
* `lib/lean/libleanshared.{so,dylib}` holds no code. It defines the same names as absolute symbols. The executable is
  loaded at a fixed address, so once this library is loaded the host's linker binds plugins to the executable.

Plugins are ordinary shared libraries of the host, loaded with `cosmo_dlopen`.
*/
#ifdef __COSMOPOLITAN__
#include <cosmo.h>
#include <dlfcn.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>

extern "C" {
struct lean_cosmo_sym { char const * name; void * addr; };
/* Core symbols, always visible. */
extern lean_cosmo_sym const lean_cosmo_symtab[] __attribute__((weak));
extern uint64_t const lean_cosmo_symtab_size __attribute__((weak));
/* Symbols of the other tools in the executable (Lake, ...). Only visible to the tool that initializes them: the
   interpreter must not call native code whose module was never initialized. */
extern lean_cosmo_sym const lean_cosmo_symtab_lake[] __attribute__((weak));
extern uint64_t const lean_cosmo_symtab_lake_size __attribute__((weak));
bool lean_cosmo_lake_visible = false;
}

namespace {
thread_local std::string g_error;
thread_local bool g_has_error = false;
/* Lake is linked into the executable; this handle stands for `libLake_shared`. */
char g_lake_handle;

void set_error(std::string const & msg) { g_error = msg; g_has_error = true; }

void set_host_error(std::string const & what) {
    char const * e = cosmo_dlerror();
    set_error(what + (e && *e ? std::string(": ") + e : std::string()));
}

void * search(lean_cosmo_sym const * tab, uint64_t n, char const * name) {
    uint64_t lo = 0, hi = n;
    while (lo < hi) {
        uint64_t mid = (lo + hi) / 2;
        int c = strcmp(name, tab[mid].name);
        if (c == 0) return tab[mid].addr;
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return nullptr;
}

void * search_core(char const * name) {
    return &lean_cosmo_symtab_size ? search(lean_cosmo_symtab, lean_cosmo_symtab_size, name) : nullptr;
}

void * search_lake(char const * name) {
    return &lean_cosmo_symtab_lake_size ? search(lean_cosmo_symtab_lake, lean_cosmo_symtab_lake_size, name) : nullptr;
}

/* Load a library of absolute symbols and check that it was generated for this executable. */
bool load_symbols(char const * name, void const * table) {
    char exe[PATH_MAX];
    if (!realpath(GetProgramExecutableName(), exe)) { set_error("failed to locate the executable"); return false; }
    std::string dir(exe);
    dir.resize(dir.rfind('/'));
    std::string path = dir + "/../lib/lean/" + name + (IsXnu() ? ".dylib" : ".so");
    void * h = cosmo_dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!h) { set_host_error("failed to load " + path); return false; }
    std::string anchor = std::string(name) + "_symtab";
    if (cosmo_dlsym(h, anchor.c_str()) != table) {
        set_error(path + " does not belong to " + exe + "; only the toolchain's own programs can load plugins");
        return false;
    }
    return true;
}

enum class state { unloaded, loaded, failed };
pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
state g_state = state::unloaded;
std::string g_load_error;

/* Make the executable's symbols visible to the host's linker, once. */
bool ensure_symbols() {
    pthread_mutex_lock(&g_lock);
    if (g_state == state::unloaded) {
        bool ok = load_symbols("libleanshared", lean_cosmo_symtab) && load_symbols("libLake_shared", lean_cosmo_symtab_lake);
        if (!ok) g_load_error = g_error;
        g_state = ok ? state::loaded : state::failed;
    }
    bool ok = g_state == state::loaded;
    if (!ok) set_error(g_load_error);
    pthread_mutex_unlock(&g_lock);
    return ok;
}
}

extern "C" void * lean_cosmo_dlopen(char const * path) {
    g_has_error = false;
    char const * bn = strrchr(path, '/');
    if (strncmp(bn ? bn + 1 : path, "libLake_shared.", 15) == 0) {
        lean_cosmo_lake_visible = true;
        return &g_lake_handle;
    }
    if (!ensure_symbols()) return nullptr;
    void * h = cosmo_dlopen(path, RTLD_LAZY | RTLD_GLOBAL);
    if (!h) set_host_error(path);
    return h;
}

extern "C" void * lean_cosmo_dlsym(void * handle, char const * name) {
    g_has_error = false;
    void * r = nullptr;
    if (handle == &g_lake_handle) {
        r = search_lake(name);
    } else if (handle) {
        r = cosmo_dlsym(handle, name);
    } else {
        r = search_core(name);
        if (!r && lean_cosmo_lake_visible) r = search_lake(name);
        // plugins; `RTLD_DEFAULT` is -2 on macOS
        if (!r && g_state == state::loaded) r = cosmo_dlsym(IsXnu() ? reinterpret_cast<void *>(-2l) : nullptr, name);
    }
    if (!r) set_error(std::string("undefined symbol: ") + name);
    return r;
}

extern "C" char const * lean_cosmo_dlerror() {
    if (!g_has_error) return nullptr;
    g_has_error = false;
    return g_error.c_str();
}

/* The host is only known at run time. The names differ from the official ones because native code is incompatible. */
extern "C" char const * lean_cosmo_platform_target() {
    return IsXnu() ? "arm64-apple-darwin-cosmo" : "aarch64-unknown-linux-cosmo";
}
#endif
