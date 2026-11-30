#ifndef STRING_H
#define STRING_H

#include "types.h"

/* Forward declarations */
size_t strlen(const char* s);
int strcmp(const char* a, const char* b);
int strncmp(const char* a, const char* b, size_t n);
int strncasecmp(const char* a, const char* b, size_t n);
char* strcpy(char* dst, const char* src);
char* strncpy(char* dst, const char* src, size_t n);
void* memcpy(void* dst, const void* src, size_t n);
void* memset(void* dst, int c, size_t n);
int memcmp(const void* a, const void* b, size_t n);

/* Additional functions */
char* strcat(char* dst, const char* src);
char* strncat(char* dst, const char* src, size_t n);
char* strchr(const char* str, int c);
char* strrchr(const char* str, int c);
void* memmove(void* dst, const void* src, size_t n);
void* memchr(const void* s, int c, size_t n);
void bzero(void* s, size_t n);

#endif /* STRING_H */