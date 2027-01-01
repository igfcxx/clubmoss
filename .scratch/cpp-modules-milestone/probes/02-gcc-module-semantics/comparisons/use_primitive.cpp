import beans;

auto main() -> int {
    return beans::Primitive{1} == beans::Primitive{1}
            && beans::Primitive{1} != beans::Primitive{2} ? 0 : 1;
}
