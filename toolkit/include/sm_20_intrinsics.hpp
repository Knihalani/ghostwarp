#pragma once
#define __GW_D static __inline__ __attribute__((always_inline)) __attribute__((device))
__GW_D size_t __cvta_generic_to_global(const void *p) { return (size_t)(__attribute__((address_space(1))) void *)p; }
__GW_D size_t __cvta_generic_to_shared(const void *p) { return (size_t)(__attribute__((address_space(3))) void *)p; }
__GW_D size_t __cvta_generic_to_constant(const void *p) { return (size_t)(__attribute__((address_space(4))) void *)p; }
__GW_D size_t __cvta_generic_to_local(const void *p) { return (size_t)(__attribute__((address_space(5))) void *)p; }
#undef __GW_D
