/* C half of the package (stub). Prototype: scratchpad python-apps/bind. Talks to the engine through ghostwarp.h and llm.h only. */
#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include "ghostwarp/ghostwarp.h"

static PyObject* raise_gw(gwResult r) {
  char detail[1024];
  gwGetLastErrorDetail(detail, sizeof detail);
  return PyErr_Format(PyExc_RuntimeError, "%s: %s", gwErrorString(r), detail);
}
static PyObject* device_name(PyObject* self, PyObject* unused) {
  gwDeviceInfo info = {.struct_size = sizeof info};
  gwResult r = gwDeviceGetInfo(&info);
  return r == GW_OK ? PyUnicode_FromString(info.name) : raise_gw(r);
}
static PyObject* pass_names(PyObject* self, PyObject* unused) {
  PyObject* list = PyList_New(0);
  const char* name;
  for (uint32_t i = 0; list && (name = gwPassName(i)); i++) {
    PyObject* s = PyUnicode_FromString(name);
    if (!s || PyList_Append(list, s)) { Py_XDECREF(s); Py_CLEAR(list); break; }
    Py_DECREF(s);
  }
  return list;
}
static PyMethodDef methods[] = {{"device_name", device_name, METH_NOARGS, "Name of the device."}, {"pass_names", pass_names, METH_NOARGS, "Planner passes in order."}, {0}};
static struct PyModuleDef module = {PyModuleDef_HEAD_INIT, "_core", NULL, 0, methods};
PyMODINIT_FUNC PyInit__core(void) { return PyModule_Create(&module); }
