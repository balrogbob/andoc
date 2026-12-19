// spam.c - a tiny CPython extension module.
#define PY_SSIZE_T_CLEAN
#include <Python.h>

static PyObject *spam_add(PyObject *self, PyObject *args) {
  long a, b;
  if (!PyArg_ParseTuple(args, "ll", &a, &b))
    return NULL;
  return PyLong_FromLong(a + b);
}

static PyObject *spam_name(PyObject *self, PyObject *args) {
  return PyUnicode_FromString("spam");
}

static PyMethodDef methods[] = {
    {"add", spam_add, METH_VARARGS, "add two integers"},
    {"name", spam_name, METH_NOARGS, "module name"},
    {NULL, NULL, 0, NULL},
};

static struct PyModuleDef module = {PyModuleDef_HEAD_INIT, "spam", NULL, -1, methods};

PyMODINIT_FUNC PyInit_spam(void) { return PyModule_Create(&module); }
