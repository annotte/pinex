#undef TARGET_OS_CPP_BUILTINS
#define TARGET_OS_CPP_BUILTINS()          \
  do {                                    \
    builtin_define ("__pinex__");      \
    builtin_define ("__Pinex__");      \
    builtin_assert ("system=pinex");   \
  } while (0)

#undef STARTFILE_SPEC
#define STARTFILE_SPEC \
  "%{!shared:crt0.o%s} crti.o%s crtbegin.o%s"

#undef ENDFILE_SPEC
#define ENDFILE_SPEC \
  "%{!shared:crtend.o%s} crtn.o%s"

#undef LIB_SPEC
#define LIB_SPEC \
  "%{!nolibc:-lpinex} %{!nolibc:-lgcc}"

#undef LINK_SPEC
#define LINK_SPEC \
  "%{!T:-T pinex.ld}"

#undef DEFAULT_SYSROOT
#define DEFAULT_SYSROOT "/"

#undef STANDARD_INCLUDE_DIR
#define STANDARD_INCLUDE_DIR "/usr/include"

#undef STANDARD_STARTFILE_PREFIX_1
#define STANDARD_STARTFILE_PREFIX_1 "/usr/lib"

#undef STANDARD_STARTFILE_PREFIX_2
#define STANDARD_STARTFILE_PREFIX_2 "/lib"
