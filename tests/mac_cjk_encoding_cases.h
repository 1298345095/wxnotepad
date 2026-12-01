const std::array<Codec, 4> codecs = {{
    {10008, "Simplified Chinese (Mac)", "Mac GB-2312", "x-mac-chinesesimp", "\xb0\xa1\xb0\xa2", "啊阿", "Chinese"},
    {10002, "Traditional Chinese (Mac)", "Mac Big5", "x-mac-chinesetrad", "\xa4\xa2\xa4\xa3", "丐不", "Chinese"},
    {10001, "Mac Japanese", "Mac Japanese", "x-mac-japanese", "\x82\xa0\x82\xa2", "あい", "Japanese"},
    {10003, "Mac Korean", "Mac Korean", "x-mac-korean", "\xb0\xa1\xb0\xa2", "가각", "Korean"},
}};
const std::array<std::vector<const char*>, 4> macCjkAliases = {{
    {"x-mac-chinesesimp", "xmacchinesesimp"},
    {"x-mac-chinesetrad", "xmacchinesetrad"},
    {"x-mac-japanese", "xmacjapanese"},
    {"x-mac-korean", "xmackorean"},
}};
