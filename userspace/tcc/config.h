
#ifndef CONFIG_H
#define CONFIG_H

#define TCC_VERSION "0.9.27-pinex"

#define TCC_TARGET_X86_64 1

#define CONFIG_TCC_STATIC 1

#define CONFIG_TCC_BCHECK 0

#define CONFIG_TCC_BACKTRACE 0

#define TARGETOS_Pinex 1

#define CONFIG_SYSROOT ""
#define CONFIG_TCCDIR "/bin"
#define CONFIG_TCC_CRTPREFIX "/bin"
#define CONFIG_TCC_ELFINTERP "/lib/ld.so"
#define CONFIG_TCC_SYSINCLUDEPATHS "{B}/include"
#define CONFIG_TCC_LIBPATHS "{B}:/lib:/usr/lib"

#define CONFIG_TCC_SEMLOCK 0

#define TCC_IS_NATIVE 1

#define CONFIG_VERSION "0.9.27-pinex"

#ifndef ONE_SOURCE
#define ONE_SOURCE 1
#endif

#endif
