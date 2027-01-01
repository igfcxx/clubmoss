// GCC 16.2 accepts this through its documented missing partition visibility rules.
// Do not use it as a portable design: keep helpers needed by inline/template
// bodies in an interface unit, or publish them deliberately.
import leak;

auto main() -> int { return leak::call() == 5 ? 0 : 1; }
