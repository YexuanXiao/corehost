#include <windows.h>
#include <wchar.h>
#include <string_view>

void print(auto h, std::wstring_view s)
{
    DWORD written;
    WriteConsoleW(h, s.data(), static_cast<DWORD>(s.length()), &written, nullptr);
}

void press_anykey_to_continue(auto h)
{
    INPUT_RECORD rec;
    DWORD read;
    while (ReadConsoleInput(h, &rec, 1, &read))
    {
        if (rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown)
            return;
    }
}
// clang-format off
int main()
{
    auto hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    auto hIn = GetStdHandle(STD_INPUT_HANDLE);
    print(hOut, L"[en] It was the best of times, it was the worst of times.\n");
    print(hOut, L"[zh] 天地玄黄，宇宙洪荒。日月盈昃，辰宿列张。\n");
    print(hOut, L"[hi] सिय राममय सब जग जानी।\n");
    print(hOut, L"[es] Muchos años después, frente al pelotón de fusilamiento…\n");
    print(hOut, L"[fr] Toutes les grandes personnes ont d'abord été des enfants.\n");
    print(hOut, L"[ar] كان يا ما كان في سالف العصر والأوان.\n");
    print(hOut, L"[bn] যদি তোর ডাক শুনে কেউ না আসে তবে একলা চলো রে।\n");
    print(hOut, L"[pt] Uma noite destas, vindo da cidade para o Engenho Novo.\n");
    print(hOut, L"[ru] Все смешалось в доме Облонских.\n");
    print(hOut, L"[ur] دلِ ناداں تجھے ہوا کیا ہے، آخر اس درد کی دوا کیا ہے\n");
    print(hOut, L"[id] Orang memanggil aku Minke.\n");
    print(hOut, L"[de] Grau, teurer Freund, ist alle Theorie.\n");
    print(hOut, L"[ja] 国境の長いトンネルを抜けると雪国であった。\n");
    print(hOut, L"[mr] जो जे वांछिल तो ते लाहो।\n");
    print(hOut, L"[te] దేశమును ప్రేమించుమన్నా, మనుష్యులను ప్రేమించుమన్నా.\n");
    print(hOut, L"[tr] Sevelim, sevilelim, dünya kimseye kalmaz.\n");
    print(hOut, L"[ta] யாதும் ஊரே யாவரும் கேளிர்.\n");
    print(hOut, L"[vi] Trăm năm trong cõi người ta, chữ tài chữ mệnh khéo là ghét nhau.\n");
    print(hOut, L"[pa] بلھیا کی جاناں میں کون\n");
    print(hOut, L"[ko] 나 보기가 역겨워 가실 때에는\n");
    print(hOut, L"[fa] بنی آدم اعضای یک پیکرند که در آفرینش ز یک گوهرند\n");
    print(hOut, L"[ha] Komai nisan jifa, ƙasa zai faɗo.\n");
    print(hOut, L"[th] ในน้ำมีปลา ในนามีข้าว\n");
    print(hOut, L"[gu] મારું જીવન એ જ મારો સંદેશ છે.\n");
    print(hOut, L"Emoji: 😀 😃 😄 😁 🥰 😎 🤔 😴 😷 🥳  |  skin: 👍 👍🏻 👍🏼 👍🏽 👍🏾 👍🏿\n");
    print(hOut, L"ZWJ: 👨‍👩‍👧‍👦 👨‍💻 👩‍🚀 🧑‍🎓 🏳️‍🌈 👩‍❤️‍👨 🧑‍🌾 👨‍🍳 🐻‍❄️\n");
    print(hOut, L"VS15/VS16: ❤︎ ❤️  ☀︎ ☀️  ✈︎ ✈️  ✔︎ ✔️  |  combining: e\u0301  a\u0308\u0301  o\u0328\u0304\n");
    print(hOut, L"BIDI: Hello مرحبا World 2027  | 中文 English abc  |  abc 123 مرحبا 456 def\n");
    press_anykey_to_continue(hIn);
    return 0;
}
// clang-format on
