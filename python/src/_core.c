/* C half of the Python package: device arrays, modules and launches over the public C API (ghostwarp.h).
 *
 * Threads. Every call that can wait or compile releases the GIL. Launches do too: a launch may compile its kernel, run it on the calling thread, or wait for
 * another thread that is launching.
 *
 * Lifetime. Dropping an Array never waits. Memory of our own is freed in stream order (gwMemFreeAsync). Memory borrowed from another object, for
 * example a NumPy array, stays referenced until the device has finished with it: see `Retired`. */
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#include <stdbool.h>
#include <stddef.h>
#include <structmember.h>

#include "ghostwarp/ghostwarp.h"

enum { MAX_DIMS = 8, MAX_ARGS = 64, MAX_ARG_BYTES = 4096 };

static PyObject* Error; /* ghostwarp.Error(message), with the attributes code and name */

/* Sets ghostwarp.Error from the last error of this thread. Returns NULL, so callers can return its result. */
static PyObject* raise_gw(gwResult r) {
  char detail[2048] = "";
  gwGetLastErrorDetail(detail, sizeof detail);
  PyObject* text = PyUnicode_FromFormat(detail[0] ? "%s: %s" : "%s", gwErrorString(r), detail);
  PyObject* e = text ? PyObject_CallOneArg(Error, text) : NULL;
  Py_XDECREF(text);
  PyObject *code = PyLong_FromLong(r), *name = PyUnicode_FromString(gwErrorName(r));
  if (e && code && name && !PyObject_SetAttrString(e, "code", code) && !PyObject_SetAttrString(e, "name", name)) PyErr_SetObject(Error, e);
  Py_XDECREF(e); Py_XDECREF(code); Py_XDECREF(name);
  return NULL;
}

/* ---- element types: identified by their struct-module character ---------------------------------------------------- */

static int element_size(char format) {
  switch (format) {
    case '?': case 'b': case 'B': return 1;
    case 'h': case 'H': case 'e': return 2;
    case 'i': case 'I': case 'f': return 4;
    case 'l': case 'L': case 'd': return 8;
    default: return 0;
  }
}
static bool is_float(char format) { return format == 'e' || format == 'f' || format == 'd'; }

/* The character for a buffer's format string, or 0. 'q' is another name of 'l' here, and a leading '@' or '=' changes nothing for one element. */
static char buffer_format(const Py_buffer* b) {
  const char* f = b->format ? b->format : "B";
  if (*f == '@' || *f == '=' || *f == '<') f++;
  if (!f[0] || f[1]) return 0;
  const char c = f[0] == 'q' ? 'l' : f[0] == 'Q' ? 'L' : f[0];
  return element_size(c) == b->itemsize ? c : 0;
}

/* ---- Array --------------------------------------------------------------------------------------------------------- */

typedef struct {
  PyObject_HEAD
  void* ptr;
  Py_ssize_t nbytes, shape[MAX_DIMS], strides[MAX_DIMS];
  int ndim;
  char format[2];      /* element type and NUL: what the buffer protocol hands out */
  enum { EMPTY, OWNED, BORROWED, VIEW } kind;
  PyObject* base;      /* VIEW: the Array that owns the memory */
  Py_buffer* imported; /* BORROWED: keeps the exporting object alive */
} Array;
static PyTypeObject ArrayType;

/* Imported memory whose Array is gone but which the device may still use. Guarded by the GIL. */
typedef struct Retired { struct Retired* next; Py_buffer* buffer; uint64_t epoch; } Retired;
static Retired* retired;

static void release_retired(void) {
  uint64_t submitted, completed;
  if (!retired || gwStreamEpoch(NULL, &submitted, &completed) != GW_OK) return;
  Retired *done = NULL, **link = &retired;
  while (*link) {
    Retired* r = *link;
    if (r->epoch <= completed) { *link = r->next; r->next = done; done = r; }
    else link = &r->next;
  }
  while (done) { /* releasing a buffer runs foreign code, so only after the list is consistent again */
    Retired* next = done->next;
    PyBuffer_Release(done->buffer);
    PyMem_Free(done->buffer);
    PyMem_Free(done);
    done = next;
  }
}

/* shape: a tuple of non-negative ints. Fills shape, strides (row-major) and nbytes. */
static int set_shape(Array* a, const char* format, PyObject* shape) {
  const int size = format[0] && !format[1] ? element_size(format[0]) : 0;
  if (!size) { PyErr_Format(PyExc_TypeError, "unsupported element type '%s'", format); return -1; }
  const Py_ssize_t n = PyTuple_GET_SIZE(shape);
  if (n > MAX_DIMS) { PyErr_Format(PyExc_ValueError, "%zd dimensions; at most %d are supported", n, MAX_DIMS); return -1; }
  a->format[0] = format[0];
  a->ndim = (int)n;
  a->nbytes = size;
  for (Py_ssize_t i = n; i-- > 0;) {
    const Py_ssize_t d = PyNumber_AsSsize_t(PyTuple_GET_ITEM(shape, i), PyExc_OverflowError);
    if (d == -1 && PyErr_Occurred()) return -1;
    if (d < 0) { PyErr_SetString(PyExc_ValueError, "negative dimension"); return -1; }
    a->shape[i] = d;
    a->strides[i] = a->nbytes;
    if (__builtin_mul_overflow(a->nbytes, d, &a->nbytes)) { PyErr_SetString(PyExc_ValueError, "array is too large"); return -1; }
  }
  return 0;
}

static Array* new_array(PyObject* type, const char* format, PyObject* shape) {
  if (!PyType_Check(type) || !PyType_IsSubtype((PyTypeObject*)type, &ArrayType)) { PyErr_SetString(PyExc_TypeError, "expected a subclass of Array"); return NULL; }
  Array* a = (Array*)((PyTypeObject*)type)->tp_alloc((PyTypeObject*)type, 0);
  if (a && set_shape(a, format, shape)) Py_CLEAR(a);
  return a;
}

/* allocate(type, format, shape, zero) */
static PyObject* array_allocate(PyObject* self, PyObject* args) {
  PyObject *type, *shape;
  const char* format;
  int zero;
  if (!PyArg_ParseTuple(args, "OsO!p", &type, &format, &PyTuple_Type, &shape, &zero)) return NULL;
  release_retired();
  Array* a = new_array(type, format, shape);
  if (!a) return NULL;
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = gwMemAlloc(&a->ptr, (size_t)a->nbytes, GW_MEM_DEVICE | (zero ? GW_MEM_ZERO : 0));
  Py_END_ALLOW_THREADS
  if (r != GW_OK) { Py_DECREF(a); return raise_gw(r); }
  a->kind = OWNED;
  return (PyObject*)a;
}

/* borrow(type, object): shares the memory of a writable row-major buffer */
static PyObject* array_borrow(PyObject* self, PyObject* args) {
  PyObject *type, *object, *shape = NULL;
  if (!PyArg_ParseTuple(args, "OO", &type, &object)) return NULL;
  release_retired();
  Py_buffer* b = PyMem_Calloc(1, sizeof *b);
  if (!b) return PyErr_NoMemory();
  if (PyObject_GetBuffer(object, b, PyBUF_FORMAT | PyBUF_C_CONTIGUOUS | PyBUF_WRITABLE)) { PyMem_Free(b); return NULL; }
  Array* a = NULL;
  const char format[2] = {buffer_format(b), 0};
  if (!format[0]) { PyErr_Format(PyExc_TypeError, "unsupported element type '%s'", b->format ? b->format : "B"); goto fail; }
  if (!(shape = PyTuple_New(b->ndim))) goto fail;
  for (int i = 0; i < b->ndim; i++) {
    PyObject* d = PyLong_FromSsize_t(b->shape[i]);
    if (!d) goto fail;
    PyTuple_SET_ITEM(shape, i, d);
  }
  if (!(a = new_array(type, format, shape))) goto fail;
  if (a->nbytes) {
    gwResult r;
    Py_BEGIN_ALLOW_THREADS
    r = gwMemRegister(b->buf, (size_t)a->nbytes);
    Py_END_ALLOW_THREADS
    if (r != GW_OK) { raise_gw(r); goto fail; }
    a->ptr = b->buf;
  }
  a->kind = BORROWED;
  a->imported = b;
  Py_DECREF(shape);
  return (PyObject*)a;
fail:
  Py_XDECREF(shape); Py_XDECREF(a);
  PyBuffer_Release(b);
  PyMem_Free(b);
  return NULL;
}

/* view(type, array, format, shape, byte_offset): same memory, another shape */
static PyObject* array_view(PyObject* self, PyObject* args) {
  PyObject *type, *base, *shape;
  const char* format;
  Py_ssize_t offset;
  if (!PyArg_ParseTuple(args, "OO!sO!n", &type, &ArrayType, &base, &format, &PyTuple_Type, &shape, &offset)) return NULL;
  Array* a = new_array(type, format, shape);
  if (!a) return NULL;
  const Array* of = (Array*)base;
  if (offset < 0 || offset > of->nbytes || a->nbytes > of->nbytes - offset) {
    PyErr_SetString(PyExc_ValueError, "view does not fit into the array");
    Py_DECREF(a);
    return NULL;
  }
  a->ptr = a->nbytes ? (char*)of->ptr + offset : NULL;
  a->kind = VIEW;
  a->base = Py_NewRef(of->kind == VIEW ? of->base : base);
  return (PyObject*)a;
}

static void array_dealloc(Array* a) {
  if (a->kind == OWNED && a->ptr) gwMemFreeAsync(a->ptr, NULL);
  if (a->kind == BORROWED) {
    Retired* r = PyMem_Malloc(sizeof *r);
    uint64_t completed;
    /* The memory may go once the unregistration, the last operation of the stream so far, has completed. */
    if (r && a->ptr && gwMemUnregisterAsync(a->ptr, NULL) == GW_OK && gwStreamEpoch(NULL, &r->epoch, &completed) == GW_OK) {
      *r = (Retired){retired, a->imported, r->epoch};
      retired = r;
    } else {
      PyMem_Free(r);
      if (a->ptr) gwDeviceSync(); /* no way to know when it is unused: wait */
      PyBuffer_Release(a->imported);
      PyMem_Free(a->imported);
    }
  }
  Py_XDECREF(a->base);
  Py_TYPE(a)->tp_free((PyObject*)a);
}

/* Buffer protocol: waits for the device, then hands out the memory itself. GW_HOST_KEEP, because the engine cannot see when the view is used. */
static int array_getbuffer(PyObject* self, Py_buffer* view, int flags) {
  static char nothing[8]; /* consumers dislike NULL, also for empty arrays */
  Array* a = (Array*)self;
  gwResult r = GW_OK;
  view->obj = NULL;
  if ((flags & PyBUF_F_CONTIGUOUS) == PyBUF_F_CONTIGUOUS && a->ndim > 1) { PyErr_SetString(PyExc_BufferError, "the array is row-major"); return -1; }
  Py_BEGIN_ALLOW_THREADS
  if (a->nbytes) r = gwHostAccess(a->ptr, (size_t)a->nbytes, GW_READ_WRITE | GW_HOST_KEEP);
  else r = gwPeekError();
  Py_END_ALLOW_THREADS
  if (r != GW_OK) { raise_gw(r); return -1; }
  *view = (Py_buffer){.buf = a->nbytes ? a->ptr : nothing, .obj = Py_NewRef(self), .len = a->nbytes, .itemsize = element_size(a->format[0]), .readonly = 0,
                      .ndim = a->ndim, .format = flags & PyBUF_FORMAT ? a->format : NULL, .shape = flags & PyBUF_ND ? a->shape : NULL,
                      .strides = (flags & PyBUF_STRIDES) == PyBUF_STRIDES ? a->strides : NULL};
  if (!(flags & PyBUF_ND)) view->ndim = 1; /* a plain run of bytes */
  return 0;
}
static PyBufferProcs array_buffer = {array_getbuffer, NULL};

/* write(object): copies a row-major buffer of the same size into the array, in stream order. object may be reused at once. */
static PyObject* array_write(PyObject* self, PyObject* object) {
  Array* a = (Array*)self;
  Py_buffer b;
  if (PyObject_GetBuffer(object, &b, PyBUF_C_CONTIGUOUS)) return NULL;
  if (b.len != a->nbytes) {
    PyErr_Format(PyExc_ValueError, "%zd bytes for an array of %zd bytes", b.len, a->nbytes);
    PyBuffer_Release(&b);
    return NULL;
  }
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = gwMemcpyFromHost(a->ptr, b.buf, (size_t)b.len, NULL);
  Py_END_ALLOW_THREADS
  PyBuffer_Release(&b);
  if (r != GW_OK) return raise_gw(r);
  Py_RETURN_NONE;
}
/* read(object): waits, then copies the array into a writable row-major buffer of the same size */
static PyObject* array_read(PyObject* self, PyObject* object) {
  Array* a = (Array*)self;
  Py_buffer b;
  if (PyObject_GetBuffer(object, &b, PyBUF_C_CONTIGUOUS | PyBUF_WRITABLE)) return NULL;
  if (b.len != a->nbytes) {
    PyErr_Format(PyExc_ValueError, "an array of %zd bytes into %zd bytes", a->nbytes, b.len);
    PyBuffer_Release(&b);
    return NULL;
  }
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = b.len ? gwMemcpy(b.buf, a->ptr, (size_t)b.len, GW_STREAM_BLOCKING) : gwDeviceSync();
  Py_END_ALLOW_THREADS
  PyBuffer_Release(&b);
  if (r != GW_OK) return raise_gw(r);
  Py_RETURN_NONE;
}
/* copy_from(array): device copy in stream order */
static PyObject* array_copy_from(PyObject* self, PyObject* other) {
  Array *a = (Array*)self, *b = (Array*)other;
  if (!PyObject_TypeCheck(other, &ArrayType)) { PyErr_SetString(PyExc_TypeError, "expected an Array"); return NULL; }
  if (b->nbytes != a->nbytes) { PyErr_Format(PyExc_ValueError, "%zd bytes for an array of %zd bytes", b->nbytes, a->nbytes); return NULL; }
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = gwMemcpy(a->ptr, b->ptr, (size_t)a->nbytes, NULL);
  Py_END_ALLOW_THREADS
  if (r != GW_OK) return raise_gw(r);
  Py_RETURN_NONE;
}

static PyObject* array_shape(PyObject* self, void* unused) {
  const Array* a = (Array*)self;
  PyObject* t = PyTuple_New(a->ndim);
  for (int i = 0; t && i < a->ndim; i++) {
    PyObject* d = PyLong_FromSsize_t(a->shape[i]);
    if (!d) Py_CLEAR(t);
    else PyTuple_SET_ITEM(t, i, d);
  }
  return t;
}
static PyObject* array_ptr(PyObject* self, void* unused) { return PyLong_FromVoidPtr(((Array*)self)->ptr); }
static PyObject* array_format(PyObject* self, void* unused) { return PyUnicode_FromString(((Array*)self)->format); }

static PyGetSetDef array_getset[] = {{"shape", array_shape, NULL, "Extents, slowest first."},
                                     {"ptr", array_ptr, NULL, "Device address."},
                                     {"format", array_format, NULL, "Element type as a struct-module character."},
                                     {0}};
static PyMemberDef array_members[] = {{"nbytes", T_PYSSIZET, offsetof(Array, nbytes), READONLY, "Size in bytes."}, {"ndim", T_INT, offsetof(Array, ndim), READONLY, "Number of dimensions."}, {0}};
static PyMethodDef array_methods[] = {{"_write", array_write, METH_O, "Copy a host buffer into the array."},
                                      {"_read", array_read, METH_O, "Copy the array into a host buffer."},
                                      {"_copy_from", array_copy_from, METH_O, "Copy another array into this one."},
                                      {0}};
static PyTypeObject ArrayType = {PyVarObject_HEAD_INIT(NULL, 0).tp_name = "ghostwarp._core.Array", .tp_basicsize = sizeof(Array),
                                 .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE, .tp_dealloc = (destructor)array_dealloc, .tp_as_buffer = &array_buffer,
                                 .tp_getset = array_getset, .tp_members = array_members, .tp_methods = array_methods};

/* ---- Module -------------------------------------------------------------------------------------------------------- */

typedef struct { PyObject_HEAD gwModule handle; } Module;

static int module_init(Module* m, PyObject* args, PyObject* kwargs) {
  const char* image;
  Py_ssize_t n;
  if (!PyArg_ParseTuple(args, "s#", &image, &n)) return -1;
  if (m->handle) { PyErr_SetString(PyExc_RuntimeError, "module is already loaded"); return -1; }
  const gwModuleOptions o = {.struct_size = sizeof o, .contract = (uint32_t)GW_CONTRACT_INHERIT, .eager = 1};
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = gwModuleLoadData(&m->handle, image, (size_t)n, &o);
  Py_END_ALLOW_THREADS
  if (r != GW_OK) { m->handle = NULL; raise_gw(r); return -1; }
  return 0;
}
static void module_dealloc(Module* m) {
  if (m->handle) {
    Py_BEGIN_ALLOW_THREADS
    gwModuleUnload(m->handle);
    Py_END_ALLOW_THREADS
  }
  Py_TYPE(m)->tp_free((PyObject*)m);
}
static PyObject* module_kernels(PyObject* self, void* unused) {
  gwModule h = ((Module*)self)->handle;
  uint32_t n = 0;
  gwResult r = h ? gwModuleListFunctions(h, NULL, &n) : GW_ERROR_INVALID_HANDLE;
  const char** names = r == GW_OK ? PyMem_Calloc(n + 1, sizeof *names) : NULL;
  if (r == GW_OK && !names) return PyErr_NoMemory();
  if (r == GW_OK) r = gwModuleListFunctions(h, names, &n);
  PyObject* t = r == GW_OK ? PyTuple_New(n) : raise_gw(r);
  for (uint32_t i = 0; t && i < n; i++) {
    PyObject* s = PyUnicode_FromString(names[i]);
    if (!s) Py_CLEAR(t);
    else PyTuple_SET_ITEM(t, i, s);
  }
  PyMem_Free(names);
  return t;
}
static PyGetSetDef module_getset[] = {{"kernels", module_kernels, NULL, "Names of the kernels."}, {0}};
static PyTypeObject ModuleType = {PyVarObject_HEAD_INIT(NULL, 0).tp_name = "ghostwarp._core.Module", .tp_basicsize = sizeof(Module), .tp_flags = Py_TPFLAGS_DEFAULT,
                                  .tp_new = PyType_GenericNew, .tp_init = (initproc)module_init, .tp_dealloc = (destructor)module_dealloc, .tp_getset = module_getset};

/* ---- Kernel -------------------------------------------------------------------------------------------------------- */

/* One Python argument and where it goes in the parameter block. */
typedef struct {
  char kind;     /* 'i' integer, 'f' float, 'p' pointer or any 8-byte integer, 'a' pointer followed by ndim 32-bit extents, 's' raw bytes */
  char element;  /* 'p', 'a': required element type, 0 for any */
  uint8_t ndim;  /* 'a' */
  uint16_t bytes, offset;
} Param;
typedef struct {
  PyObject_HEAD
  vectorcallfunc call;
  gwFunction handle;
  PyObject *module, *name;
  uint32_t bytes, flags;
  int count;
  Param params[MAX_ARGS];
} Kernel;
static PyObject *str_grid, *str_block, *str_dim, *str_shared;

static int parse_dim3(PyObject* o, const char* what, gwDim3* out) {
  uint32_t v[3] = {1, 1, 1};
  PyObject* const* items = PyTuple_Check(o) ? &PyTuple_GET_ITEM(o, 0) : &o;
  const Py_ssize_t n = PyTuple_Check(o) ? PyTuple_GET_SIZE(o) : 1;
  if (n < 1 || n > 3) goto bad;
  for (Py_ssize_t i = 0; i < n; i++) {
    const Py_ssize_t d = PyNumber_AsSsize_t(items[i], PyExc_OverflowError);
    if (d == -1 && PyErr_Occurred()) {
      if (PyErr_ExceptionMatches(PyExc_TypeError)) goto bad;
      return -1;
    }
    if (d < 0 || d > UINT32_MAX) { PyErr_Format(PyExc_ValueError, "%s=%zd is out of range", what, d); return -1; }
    v[i] = (uint32_t)d;
  }
  *out = (gwDim3){v[0], v[1], v[2]};
  return 0;
bad:
  PyErr_Format(PyExc_TypeError, "%s must be an int or a tuple of one to three ints (x, y, z)", what);
  return -1;
}

static int bad_argument(const Kernel* k, int i, PyObject* got, const char* expected) {
  PyErr_Format(PyExc_TypeError, "%U: argument %d must be %s, not %.200s%s", k->name, i + 1, expected, Py_TYPE(got)->tp_name,
               PyObject_CheckBuffer(got) && !PyBytes_Check(got) ? " (use gw.array(x) to copy it to the device or gw.asarray(x) to share it)" : "");
  return -1;
}

/* Writes argument i into the parameter block. Values are range-checked, never truncated. */
static int pack(const Kernel* k, int i, PyObject* o, char* block) {
  const Param* p = &k->params[i];
  char* at = block + p->offset;
  if (PyObject_TypeCheck(o, &ArrayType)) {
    const Array* a = (Array*)o;
    if (p->kind != 'p' && p->kind != 'a') return bad_argument(k, i, o, p->kind == 'f' ? "a number" : p->kind == 'i' ? "an integer" : "bytes");
    if (p->element && p->element != a->format[0]) {
      PyErr_Format(PyExc_TypeError, "%U: argument %d has element type '%s', the kernel expects '%c'", k->name, i + 1, a->format, p->element);
      return -1;
    }
    memcpy(at, &a->ptr, 8);
    if (p->kind == 'p') return 0;
    if (a->ndim != p->ndim) {
      PyErr_Format(PyExc_TypeError, "%U: argument %d has %d dimension(s), the kernel expects %d", k->name, i + 1, a->ndim, p->ndim);
      return -1;
    }
    if (a->nbytes / element_size(a->format[0]) > INT32_MAX) { /* the kernel computes positions with 32 bits */
      PyErr_Format(PyExc_ValueError, "%U: argument %d has more than 2**31 - 1 elements; use a ptr() parameter and 64-bit indices", k->name, i + 1);
      return -1;
    }
    for (int d = 0; d < a->ndim; d++) {
      if (a->shape[d] > INT32_MAX) { PyErr_Format(PyExc_ValueError, "%U: argument %d has an extent over 2**31 - 1", k->name, i + 1); return -1; }
      const uint32_t extent = (uint32_t)a->shape[d];
      memcpy(at + 8 + 4 * d, &extent, 4);
    }
    return 0;
  }
  if (p->kind == 'a') return bad_argument(k, i, o, "a ghostwarp array");
  if (p->kind == 's') {
    if (!PyBytes_Check(o)) return bad_argument(k, i, o, "bytes");
    if (PyBytes_GET_SIZE(o) != p->bytes) {
      PyErr_Format(PyExc_ValueError, "%U: argument %d needs %d bytes, got %zd", k->name, i + 1, p->bytes, PyBytes_GET_SIZE(o));
      return -1;
    }
    memcpy(at, PyBytes_AS_STRING(o), p->bytes);
    return 0;
  }
  if (p->kind == 'f') {
    const double v = PyFloat_AsDouble(o);
    if (v == -1 && PyErr_Occurred()) return PyErr_ExceptionMatches(PyExc_TypeError) ? bad_argument(k, i, o, "a number") : -1;
    if (p->bytes == 2) return PyFloat_Pack2(v, at, 1);
    const float f = (float)v;
    if (p->bytes == 4) memcpy(at, &f, 4);
    else memcpy(at, &v, 8);
    return 0;
  }
  PyObject* n = PyNumber_Index(o);
  if (!n) return PyErr_ExceptionMatches(PyExc_TypeError) ? bad_argument(k, i, o, p->kind == 'p' ? "a ghostwarp array or an address" : "an integer") : -1;
  int overflow;
  long long v = PyLong_AsLongLongAndOverflow(n, &overflow);
  if (overflow > 0 && p->bytes == 8) { /* the upper half of the unsigned range */
    v = (long long)PyLong_AsUnsignedLongLong(n);
    overflow = PyErr_Occurred() != NULL;
    PyErr_Clear();
  }
  Py_DECREF(n);
  /* Signedness of PTX parameters is a guess, so both ranges are accepted. */
  const int bits = 8 * p->bytes;
  if (overflow || (bits < 64 && (v < -(1LL << (bits - 1)) || v >= 1LL << bits))) {
    PyErr_Format(PyExc_OverflowError, "%U: argument %d does not fit into %d bits", k->name, i + 1, bits);
    return -1;
  }
  memcpy(at, &v, p->bytes); /* little endian */
  return 0;
}

/* kernel(*args, grid=, block=, shared=0) with CUDA's meaning, or kernel(*args, dim=): exactly that many threads, blocks chosen by ghostwarp */
static PyObject* kernel_call(PyObject* self, PyObject* const* args, size_t nargsf, PyObject* keywords) {
  const Kernel* k = (Kernel*)self;
  const Py_ssize_t n = PyVectorcall_NARGS(nargsf);
  if (n != k->count) return PyErr_Format(PyExc_TypeError, "%U takes %d arguments (%zd given)", k->name, k->count, n);
  gwLaunchDesc d = {.struct_size = sizeof d, .function = k->handle, .contract = (uint32_t)GW_CONTRACT_INHERIT, .args_bytes = k->bytes};
  bool grid = false, block = false, dim = false;
  for (Py_ssize_t i = 0; keywords && i < PyTuple_GET_SIZE(keywords); i++) {
    PyObject *key = PyTuple_GET_ITEM(keywords, i), *value = args[n + i];
    if (key == str_grid || PyUnicode_Compare(key, str_grid) == 0) { grid = true; if (parse_dim3(value, "grid", &d.grid)) return NULL; }
    else if (key == str_block || PyUnicode_Compare(key, str_block) == 0) { block = true; if (parse_dim3(value, "block", &d.block)) return NULL; }
    else if (key == str_dim || PyUnicode_Compare(key, str_dim) == 0) { dim = true; if (parse_dim3(value, "dim", &d.grid)) return NULL; }
    else if (key == str_shared || PyUnicode_Compare(key, str_shared) == 0) {
      const long v = PyLong_AsLong(value);
      if (v == -1 && PyErr_Occurred()) return NULL;
      if (v < 0 || v > UINT32_MAX) { PyErr_SetString(PyExc_ValueError, "shared is out of range"); return NULL; }
      d.dynamic_shared = (uint32_t)v;
    } else return PyErr_Format(PyExc_TypeError, "%U got an unexpected keyword argument '%U'", k->name, key);
  }
  if (dim ? grid || block || d.dynamic_shared : !(grid && block))
    return PyErr_Format(PyExc_TypeError, "%U: give either grid= and block=, or dim= alone", k->name);
  if (dim) {
    if (!(k->flags & GW_FUNC_EXACT_RANGE_OK))
      return PyErr_Format(PyExc_ValueError, "%U cannot be launched with dim=: it depends on how threads are grouped into blocks (barriers, shared memory, "
                          "or thread and block numbers used other than as a global position). Use grid= and block=", k->name);
    d.flags = GW_DESC_EXACT_RANGE;
    d.block = (gwDim3){1, 1, 1};
  }
  _Alignas(16) char packed[MAX_ARG_BYTES];
  memset(packed, 0, k->bytes);
  for (int i = 0; i < k->count; i++)
    if (pack(k, i, args[i], packed)) return NULL;
  d.args = packed;
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = gwLaunchEx(&d);
  Py_END_ALLOW_THREADS
  if (r != GW_OK) return raise_gw(r);
  Py_RETURN_NONE;
}

/* Kernel(module, name, signature). signature: None, to derive it from the PTX, or a tuple with one (kind, element or None, ndim) per Python argument, kind being
 * "value", "ptr" or "array". It is checked against the parameters the PTX really has. */
static int kernel_init(Kernel* k, PyObject* args, PyObject* kwargs) {
  PyObject *module, *name, *signature;
  if (!PyArg_ParseTuple(args, "O!UO", &ModuleType, &module, &name, &signature)) return -1;
  if (k->handle) { PyErr_SetString(PyExc_RuntimeError, "kernel is already initialised"); return -1; }
  if (!((Module*)module)->handle) { raise_gw(GW_ERROR_INVALID_HANDLE); return -1; }
  const char* text = PyUnicode_AsUTF8(name);
  if (!text) return -1;
  gwFunction f;
  gwParamInfo info[MAX_ARGS];
  uint32_t n = MAX_ARGS, bytes = 0, flags = 0;
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = gwModuleGetFunction(&f, ((Module*)module)->handle, text);
  if (r == GW_OK) r = gwFunctionGetParams(f, info, &n, &bytes);
  if (r == GW_OK) r = gwFunctionGetFlags(f, &flags);
  Py_END_ALLOW_THREADS
  if (r != GW_OK) { raise_gw(r); return -1; }
  if (n > MAX_ARGS || bytes > MAX_ARG_BYTES) { PyErr_Format(PyExc_ValueError, "%U has too many parameters (%u, %u bytes)", name, n, bytes); return -1; }

  uint32_t at = 0; /* next PTX parameter */
  if (signature == Py_None) {
    for (; at < n; at++) {
      const gwParamInfo* p = &info[at];
      const char kind = p->kind == GW_PARAM_BYTES ? 's' : p->kind == GW_PARAM_FLOAT ? 'f' : p->bytes == 8 ? 'p' : 'i';
      k->params[k->count++] = (Param){.kind = kind, .bytes = p->bytes, .offset = (uint16_t)p->offset};
    }
  } else {
    if (!PyTuple_Check(signature)) { PyErr_SetString(PyExc_TypeError, "signature must be a tuple or None"); return -1; }
    for (Py_ssize_t i = 0; i < PyTuple_GET_SIZE(signature); i++) {
      const char *kind, *element;
      int ndim;
      if (!PyArg_ParseTuple(PyTuple_GET_ITEM(signature, i), "szi", &kind, &element, &ndim)) return -1;
      const uint32_t used = kind[0] == 'a' ? 1 + (uint32_t)ndim : 1;
      if (ndim < 0 || ndim > MAX_DIMS || used > n - at) goto mismatch;
      const gwParamInfo* p = &info[at];
      if (kind[0] == 'v') { /* a scalar of the given element type */
        if (!element || element_size(element[0]) != p->bytes) goto mismatch;
        k->params[k->count++] = (Param){.kind = is_float(element[0]) ? 'f' : 'i', .bytes = p->bytes, .offset = (uint16_t)p->offset};
      } else {
        if (p->bytes != 8) goto mismatch;
        for (uint32_t d = 1; d < used; d++)
          if (p[d].bytes != 4 || p[d].offset != p->offset + 4 + 4 * d) goto mismatch;
        k->params[k->count++] = (Param){.kind = kind[0], .element = element ? element[0] : 0, .ndim = (uint8_t)ndim, .bytes = 8, .offset = (uint16_t)p->offset};
      }
      at += used;
    }
    if (at != n) goto mismatch;
  }
  k->handle = f;
  k->bytes = bytes;
  k->flags = flags;
  k->module = Py_NewRef(module);
  k->name = Py_NewRef(name);
  return 0;
mismatch:
  PyErr_Format(PyExc_TypeError, "the signature given for %U does not match the parameters of the kernel", name);
  return -1;
}
static PyObject* kernel_new(PyTypeObject* type, PyObject* args, PyObject* kwargs) {
  Kernel* k = (Kernel*)type->tp_alloc(type, 0);
  if (k) k->call = kernel_call;
  return (PyObject*)k;
}
static void kernel_dealloc(Kernel* k) {
  Py_XDECREF(k->name);
  Py_XDECREF(k->module);
  Py_TYPE(k)->tp_free((PyObject*)k);
}
static PyObject* kernel_repr(PyObject* self) { return PyUnicode_FromFormat("<ghostwarp kernel %U, %d arguments>", ((Kernel*)self)->name, ((Kernel*)self)->count); }
static PyMemberDef kernel_members[] = {{"__name__", T_OBJECT_EX, offsetof(Kernel, name), READONLY, "Name in the module."}, {"flags", T_UINT, offsetof(Kernel, flags), READONLY, "GW_FUNC_* bits."}, {0}};
static PyTypeObject KernelType = {PyVarObject_HEAD_INIT(NULL, 0).tp_name = "ghostwarp._core.Kernel", .tp_basicsize = sizeof(Kernel),
                                  .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_VECTORCALL, .tp_new = kernel_new, .tp_init = (initproc)kernel_init, .tp_dealloc = (destructor)kernel_dealloc,
                                  .tp_repr = kernel_repr, .tp_call = PyVectorcall_Call, .tp_vectorcall_offset = offsetof(Kernel, call), .tp_members = kernel_members};

/* ---- device -------------------------------------------------------------------------------------------------------- */

static PyObject* core_sync(PyObject* self, PyObject* unused) {
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = gwDeviceSync();
  Py_END_ALLOW_THREADS
  release_retired();
  if (r != GW_OK) return raise_gw(r);
  Py_RETURN_NONE;
}
static PyObject* core_reset_errors(PyObject* self, PyObject* unused) {
  gwResult r;
  Py_BEGIN_ALLOW_THREADS
  r = gwResetErrors();
  Py_END_ALLOW_THREADS
  if (r != GW_OK) return raise_gw(r);
  Py_RETURN_NONE;
}
static PyObject* core_device_name(PyObject* self, PyObject* unused) {
  gwDeviceInfo info = {.struct_size = sizeof info};
  const gwResult r = gwDeviceGetInfo(&info);
  return r == GW_OK ? PyUnicode_FromString(info.name) : raise_gw(r);
}
static PyObject* core_pass_names(PyObject* self, PyObject* unused) {
  PyObject* list = PyList_New(0);
  const char* name;
  for (uint32_t i = 0; list && (name = gwPassName(i)); i++) {
    PyObject* s = PyUnicode_FromString(name);
    if (!s || PyList_Append(list, s)) Py_CLEAR(list);
    Py_XDECREF(s);
  }
  return list;
}
static PyMethodDef core_methods[] = {{"allocate", array_allocate, METH_VARARGS, "New array in device memory."},
                                     {"borrow", array_borrow, METH_VARARGS, "Array that shares the memory of a host buffer."},
                                     {"view", array_view, METH_VARARGS, "Array that shares the memory of another array."},
                                     {"sync", core_sync, METH_NOARGS, "Wait for all submitted work. Raises Error if a kernel failed."},
                                     {"reset_errors", core_reset_errors, METH_NOARGS, "Wait for all work, then forget errors of earlier kernels."},
                                     {"device_name", core_device_name, METH_NOARGS, "Name of the device."},
                                     {"pass_names", core_pass_names, METH_NOARGS, "Planner passes in order."},
                                     {0}};
static struct PyModuleDef core = {PyModuleDef_HEAD_INIT, "ghostwarp._core", NULL, -1, core_methods};

PyMODINIT_FUNC PyInit__core(void) {
  str_grid = PyUnicode_InternFromString("grid");
  str_block = PyUnicode_InternFromString("block");
  str_dim = PyUnicode_InternFromString("dim");
  str_shared = PyUnicode_InternFromString("shared");
  Error = PyErr_NewExceptionWithDoc("ghostwarp.Error", "An operation of the engine failed. code and name identify the error (gwResult).", PyExc_RuntimeError, NULL);
  PyObject* m = PyModule_Create(&core);
  if (!str_grid || !str_block || !str_dim || !str_shared || !Error || !m || PyModule_AddObjectRef(m, "Error", Error) || PyModule_AddType(m, &ArrayType) || PyModule_AddType(m, &ModuleType) ||
      PyModule_AddType(m, &KernelType)) {
    Py_XDECREF(m);
    return NULL;
  }
  return m;
}
