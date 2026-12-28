#define ROOM (__LINE__ + 1)
#define AT [__LINE__] = 1
#define TWO __LINE__, 2
#define HERE "at " __FILE__
#define VERSION "1.2.3"
#define ID(x) x
#define THIS_LINE __builtin_LINE()
#define FILE_LENGTH __builtin_strlen(__builtin_FILE())
#define FUNCTION_SIZE sizeof(__func__)
#define ODD_LINE [__LINE__ % 2] = 1
#define SHORT_PATH [sizeof(__FILE__) < 12] = 1
#define STRING_OF(x) #x
#define TEXT_OF(x) STRING_OF(x)
#define PATH_TEXT TEXT_OF(__FILE__)
#define ENTRY(code) { code, __FILE__, __FILE_NAME__, __LINE__ }
#define LINE_TEXT TEXT_OF(__LINE__)
#define CAST_LINE ((int)__LINE__)
#define LINE_IS_CONSTANT __builtin_constant_p(__LINE__)
#define BACK [(int)__LINE__ - 30] = 5
#define FIRST 0
#define LAST 7
#define TEST(f) { #f, f, __FILE__, __LINE__ }
