// A C header for the c_header_must_use test: functions it marks must-use in both spellings, one it does not mark, and
// a marked one it also defines as a macro.
[[nodiscard]] int checked_c23(void);
__attribute__((warn_unused_result)) int checked_gnu(void);
int unchecked(void);
[[nodiscard]] int wrapped(void);
#define wrapped() (wrapped())
