#ifndef TPP_RUST_ABI_CHECK_COMMON_H
#define TPP_RUST_ABI_CHECK_COMMON_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *name;
    size_t struct_size;
    size_t struct_align;
    size_t field_offset;
    size_t field_size;
} tpp_abi_field_t;

typedef struct {
    const char *name;
    uint64_t value;
} tpp_abi_u64_const_t;

typedef struct {
    const char *name;
    int64_t value;
} tpp_abi_i64_const_t;

typedef struct {
    const char *name;
    double value;
} tpp_abi_f64_const_t;

#define TPP_ABI_TYPE(T) \
    { #T, sizeof(T), _Alignof(T), 0U, sizeof(T) }

#define TPP_ABI_FIELD(T, F) \
    { #T "." #F, sizeof(T), _Alignof(T), offsetof(T, F), sizeof(((const T *)0)->F) }

#define TPP_ABI_U64(C) { #C, (uint64_t)(C) }
#define TPP_ABI_I64(C) { #C, (int64_t)(C) }
#define TPP_ABI_F64(C) { #C, (double)(C) }

#define TPP_ABI_ASSERT_U32_ENUM(T)                                                     \
    _Static_assert(sizeof(T) == sizeof(uint32_t), #T " size must match Rust u32");     \
    _Static_assert(_Alignof(T) == _Alignof(uint32_t), #T " align must match Rust u32")

#endif /* TPP_RUST_ABI_CHECK_COMMON_H */
