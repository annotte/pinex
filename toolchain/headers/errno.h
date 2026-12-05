#ifndef _PINEX_ERRNO_H
#define _PINEX_ERRNO_H
extern int errno;
#define EIO       EPINEX_IO
#define ENOENT    EPINEX_NOENT
#define EEXIST    EPINEX_EXIST
#define ENOSPC    EPINEX_NOSPC
#define ENOMEM    EPINEX_NOMEM
#define EINVAL    EPINEX_INVAL
#define ENOTDIR   EPINEX_NOTDIR
#define EISDIR    EPINEX_ISDIR
#define EACCES    EPINEX_ACCES
#define EROFS     EPINEX_ROFS
#define EBUSY     EPINEX_BUSY
#define ENOTSUP   EPINEX_NOTSUP
#endif
