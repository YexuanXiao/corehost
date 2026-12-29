#pragma once

#include <cstddef>

namespace corehost::config
{

enum class language : std::size_t
{
    none = 0,
    simplified_chinese,
    traditional_chinese,
    english,
    japanese,
    korean,
    german,
    french,
    spanish,
    italian,
    portuguese,
    brazilian_portuguese,
    russian,
    polish,
    turkish,
    dutch,
    hindi,
    bengali,
    arabic,
    urdu,
    indonesian,
    vietnamese,
    marathi,
    telugu,
    tamil,
    gujarati,
    punjabi,
    persian,
    pashto,
    hausa,
    swahili,
    thai,
    malay,
    filipino,
};

} // namespace corehost::config
