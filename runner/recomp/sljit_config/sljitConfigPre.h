/* SLJIT's configuration for the recompiler (read by sljitLir.h when SLJIT_HAVE_CONFIG_PRE is set).
 *
 * SLJIT's own executable allocators either map memory writable and executable at once, or give every function a
 * mapping of its own. The recompiler hands SLJIT the memory instead (exec_memory.h): code is always generated into a
 * buffer it passes with SLJIT_GENERATE_CODE_BUFFER, so SLJIT never allocates executable memory itself. */
#ifndef IBARA_SLJIT_CONFIG_PRE_H
#define IBARA_SLJIT_CONFIG_PRE_H

#define SLJIT_EXECUTABLE_ALLOCATOR 0
#define SLJIT_MALLOC_EXEC(size, exec_allocator_data) ((void)(size), (void)(exec_allocator_data), (void *)0)
#define SLJIT_FREE_EXEC(ptr, exec_allocator_data) ((void)(ptr), (void)(exec_allocator_data))

/* No stack utility (it would allocate memory of its own), no debug assertions, no verbose dumps. */
#define SLJIT_UTIL_STACK 0
#define SLJIT_DEBUG 0
#define SLJIT_VERBOSE 0

#endif
