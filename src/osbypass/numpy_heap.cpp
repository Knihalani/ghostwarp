// Python module _gwheap: install() puts the data of new NumPy arrays of 4 MB and more on bigheap.h, uninstall() ends that. NumPy asks for a new array for every
// intermediate result and gives it back at once; with glibc each of them is mapped, zeroed by the kernel and unmapped again.
//
// This is NumPy's own interface (NEP 49): every array remembers the handler that made it, so arrays may outlive uninstall(), and nothing changes for others. The
// setting belongs to the current context, like decimal's: threads that start later begin with NumPy's own memory.
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#define NPY_NO_DEPRECATED_API NPY_1_22_API_VERSION
#define NPY_TARGET_VERSION NPY_1_22_API_VERSION
#include <numpy/arrayobject.h>

#include <algorithm>
#include <cstring>

#include "osbypass/bigheap.h"

namespace {
using namespace gw::os;

PyObject *g_theirs, *g_ours;         // capsules
PyDataMemAllocator g_next;           // NumPy's handler, for everything small

void* new_array(void*, size_t n) {
  if (n >= kBigBlock) if (void* p = big_alloc(n)) return p;
  return g_next.malloc(g_next.ctx, n);
}
void* new_zeros(void*, size_t a, size_t b) {
  size_t n;
  if (!__builtin_mul_overflow(a, b, &n) && n >= kBigBlock) if (void* p = big_alloc(n, 64, true)) return p;
  return g_next.calloc(g_next.ctx, a, b);
}
void drop_array(void*, void* p, size_t n) { big_owns(p) ? big_free(p) : g_next.free(g_next.ctx, p, n); }
void* resize_array(void* ctx, void* p, size_t n) {
  if (!big_owns(p)) return g_next.realloc(g_next.ctx, p, n);
  if (void* q = big_realloc(p, n)) return q;
  void* q = new_array(ctx, n);       // too small now
  if (!q) return nullptr;
  std::memcpy(q, p, std::min(n, big_size(p)));
  big_free(p);
  return q;
}
PyDataMem_Handler g_handler = {"ghostwarp", 1, {nullptr, new_array, new_zeros, resize_array, drop_array}};

PyObject* use(PyObject* handler) {
  PyObject* before = PyDataMem_SetHandler(handler);
  if (!before) return nullptr;
  Py_DECREF(before);
  Py_RETURN_NONE;
}
PyObject* install(PyObject*, PyObject*) { return use(g_ours); }
PyObject* uninstall(PyObject*, PyObject*) { return use(g_theirs); }

PyMethodDef g_methods[] = {{"install", install, METH_NOARGS, "New arrays of at least 4 MB use warm huge pages."},
                           {"uninstall", uninstall, METH_NOARGS, "New arrays use NumPy's own memory again."},
                           {nullptr, nullptr, 0, nullptr}};
PyModuleDef g_module = {PyModuleDef_HEAD_INIT, "_gwheap", nullptr, -1, g_methods, nullptr, nullptr, nullptr, nullptr};
}  // namespace

PyMODINIT_FUNC PyInit__gwheap(void) {
  import_array();
  g_theirs = PyDataMem_GetHandler();
  if (!g_theirs) return nullptr;
  auto* theirs = static_cast<PyDataMem_Handler*>(PyCapsule_GetPointer(g_theirs, "mem_handler"));
  if (!theirs) return nullptr;
  g_next = theirs->allocator;
  g_ours = PyCapsule_New(&g_handler, "mem_handler", nullptr);
  return g_ours ? PyModule_Create(&g_module) : nullptr;
}
