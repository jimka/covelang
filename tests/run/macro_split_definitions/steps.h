#define STEP run(1)
#undef STEP
#define STEP run(1); run(2)
#define TWICE(x) run(x)
#undef TWICE
#define TWICE(x) run(x); run(x)
#define LAST run(4); run(5)
#undef LAST
#define LAST run(6); run(7)

#define NUMBER int
#pragma push_macro("NUMBER")
#undef NUMBER
#define NUMBER 3
#pragma pop_macro("NUMBER")

#define WHOLE int
#pragma push_macro("WHOLE")
#undef WHOLE
#define WHOLE int before; int after
#pragma pop_macro("WHOLE")
