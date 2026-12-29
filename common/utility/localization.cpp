#include "localization.hpp"

#include "libconfig/registry_config.hpp"

#include <Windows.h>

namespace corehost::localization
{

config::language system_language() noexcept
{
    const auto language_id = ::GetUserDefaultUILanguage();

    switch (PRIMARYLANGID(language_id))
    {
    case LANG_CHINESE: {
        const auto sublanguage = SUBLANGID(language_id);
        return sublanguage == SUBLANG_CHINESE_TRADITIONAL || sublanguage == SUBLANG_CHINESE_HONGKONG ||
                       sublanguage == SUBLANG_CHINESE_MACAU
                   ? config::language::traditional_chinese
                   : config::language::simplified_chinese;
    }
    case LANG_ENGLISH:
        return config::language::english;
    case LANG_JAPANESE:
        return config::language::japanese;
    case LANG_KOREAN:
        return config::language::korean;
    case LANG_GERMAN:
        return config::language::german;
    case LANG_FRENCH:
        return config::language::french;
    case LANG_SPANISH:
        return config::language::spanish;
    case LANG_ITALIAN:
        return config::language::italian;
    case LANG_PORTUGUESE:
        return SUBLANGID(language_id) == SUBLANG_PORTUGUESE_BRAZILIAN ? config::language::brazilian_portuguese
                                                                      : config::language::portuguese;
    case LANG_RUSSIAN:
        return config::language::russian;
    case LANG_POLISH:
        return config::language::polish;
    case LANG_TURKISH:
        return config::language::turkish;
    case LANG_DUTCH:
        return config::language::dutch;
    case LANG_HINDI:
        return config::language::hindi;
    case LANG_BENGALI:
        return config::language::bengali;
    case LANG_ARABIC:
        return config::language::arabic;
    case LANG_URDU:
        return config::language::urdu;
    case LANG_INDONESIAN:
        return config::language::indonesian;
    case LANG_VIETNAMESE:
        return config::language::vietnamese;
    case LANG_MARATHI:
        return config::language::marathi;
    case LANG_TELUGU:
        return config::language::telugu;
    case LANG_TAMIL:
        return config::language::tamil;
    case LANG_GUJARATI:
        return config::language::gujarati;
    case LANG_PUNJABI:
        return config::language::punjabi;
    case LANG_PERSIAN:
        return config::language::persian;
    case LANG_PASHTO:
        return config::language::pashto;
    case LANG_HAUSA:
        return config::language::hausa;
    case LANG_SWAHILI:
        return config::language::swahili;
    case LANG_THAI:
        return config::language::thai;
    case LANG_MALAY:
        return config::language::malay;
    case LANG_FILIPINO:
        return config::language::filipino;
    default:
        return config::language::english;
    }
}

config::language current_language() noexcept
{
    const auto configured = config::load_language_from_registry();
    return configured == config::language::none ? system_language() : configured;
}

} // namespace corehost::localization
