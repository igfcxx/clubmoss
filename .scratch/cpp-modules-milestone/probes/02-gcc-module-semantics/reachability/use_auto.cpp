import stdexp;

auto main() -> int {
    auto values = stdexp::make_vec();
    int sum = 0;
    for (int value : values) sum += value;
    values.push_back(4);

    auto text = stdexp::make_string();
    auto maybe_value = stdexp::make_optional(true);
    auto expected_value = stdexp::make_expected(true);
    auto span = stdexp::make_span();
    auto [pair_number, pair_text] = stdexp::make_pair();
    auto array = stdexp::make_array();
    auto path = stdexp::make_path();
    auto file = path.filename().string();
    auto ticks = stdexp::make_time().time_since_epoch().count();
    auto item = stdexp::make_item();

    return sum == 6 && values.size() == 4 && text.size() == 6 && text[0] == 'l'
            && maybe_value.value() == 7 && expected_value.value() == 9
            && span.size() == 3 && span[0] == 4 && pair_number == 11
            && pair_text.size() == 4 && array[2] == 14 && file.size() == 8
            && file[0] == 'f' && ticks == 0 && item.values.size() == 2
            && item.name.size() == 1 ? 0 : 1;
}
