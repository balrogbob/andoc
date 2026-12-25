// What the compiled library part expects from the ABI runtime, besides the
// operators new and delete, type_info and the terminate functions.
#ifndef ANDOCXX_ABI_H
#define ANDOCXX_ABI_H

extern "C" {
// The reference counted handle of a thrown object (the libc++abi functions).
void* __cxa_current_primary_exception() noexcept;
void __cxa_rethrow_primary_exception(void* object);
void __cxa_increment_exception_refcount(void* object) noexcept;
void __cxa_decrement_exception_refcount(void* object) noexcept;
}

#endif
