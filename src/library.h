// Local profile data only. No IOKit, no cable commands and no path input from the UI.
#ifndef PDC_LIBRARY_H
#define PDC_LIBRARY_H
#include <stdbool.h>
#include <stddef.h>
enum { BOOK_LIMIT=131072 };
typedef struct { char data[BOOK_LIMIT+1]; size_t size; bool ready; } ProfileBook;
typedef enum { BOOK_OK, BOOK_IO, BOOK_CONFLICT, BOOK_FORMAT, BOOK_CANCEL } BookResult;
BookResult book_load(ProfileBook *b,const char *home);
BookResult book_save(ProfileBook *b,const char *home,const char *hex);
void book_hex(const ProfileBook *b,char *hex);
// Paths come from the native file picker. Imports go to a separate preview.
BookResult share_read(ProfileBook *preview,const char *path);
BookResult share_write(const char *path,const char *hex);
#endif
