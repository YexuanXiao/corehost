// clang-format off
#include "messages.hpp"

#include "utility/abi_string.hpp"
#include "utility/localization.hpp"
#include "version.h"

#include <Windows.h>

#include <string_view>

namespace chconfig::messages
{

#define COREHOST_WIDEN_IMPL(value) L##value
#define COREHOST_WIDEN(value) COREHOST_WIDEN_IMPL(value)

struct message_set
{
    std::u16string_view help;
    std::u16string_view welcome;
    std::u16string_view app_aliases_note;
};

constexpr message_set simplified_chinese{
    .help = uR"(CoreHost %

用法：chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost 命令行配置工具。

  --help        显示此帮助。
  --welcome     显示欢迎信息。
  --register    将 CoreHost 设为默认终端。
  --unregister  重置默认终端。
)",
    .welcome = uR"(欢迎使用 CoreHost！（版本 %）

CoreHost 是 Windows conhost 的现代重实现。
它提供：
  - 丰富的虚拟终端功能
  - 默认终端集成
  - 紧凑、快速的控制台实现

CoreHost 正在积极开发中。
欢迎反馈和贡献。

项目：https://github.com/YexuanXiao/corehost
文档：https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

使用 "chconfig.exe --help" 查看用法。
使用 "chconfig.exe --register" 将 CoreHost 设为默认终端。
)",
    .app_aliases_note =
        uR"(要让 Win+X 菜单启动 CoreHost，请前往设置应用/应用/高级应用设置/应用执行别名，并开启 CoreHost 的 "wt.exe" 别名。)",
};

constexpr message_set traditional_chinese{
    .help = uR"(CoreHost %

用法：chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost 命令列設定工具。

  --help        顯示此說明。
  --welcome     顯示歡迎訊息。
  --register    將 CoreHost 設為預設終端機。
  --unregister  重設預設終端機。
)",
    .welcome = uR"(歡迎使用 CoreHost！（版本 %）

CoreHost 是 Windows conhost 的現代重新實作。
它提供：
  - 豐富的虛擬終端機功能
  - 預設終端機整合
  - 精簡、快速的控制台實作

CoreHost 正在積極開發中。
歡迎提供意見反應與貢獻。

專案：https://github.com/YexuanXiao/corehost
文件：https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

使用 "chconfig.exe --help" 查看使用方式。
使用 "chconfig.exe --register" 將 CoreHost 設為預設終端機。
)",
    .app_aliases_note =
        uR"(若要讓 Win+X 功能表啟動 CoreHost，請前往設定應用程式/應用程式/進階應用程式設定/應用程式執行別名，並開啟 CoreHost 的 "wt.exe" 別名。)",
};

constexpr message_set english{
    .help = uR"(CoreHost %

Usage: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost command-line configuration helper.

  --help        Show this help.
  --welcome     Show the welcome message.
  --register    Set CoreHost as the default terminal.
  --unregister  Reset the default terminal.
)",
    .welcome = uR"(Welcome to CoreHost! (version %)

CoreHost is a modern reimplementation of Windows conhost.
It provides:
  - Rich virtual terminal features
  - Default terminal integration
  - A compact, fast console implementation

CoreHost is under active development.
Feedback and contributions are welcome.

Project: https://github.com/YexuanXiao/corehost
Documentation: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Use "chconfig.exe --help" for usage information.
Use "chconfig.exe --register" to set CoreHost as the default terminal.
)",
    .app_aliases_note =
        uR"(To make the Win+X menu launch CoreHost, go to Settings app/Apps/Advanced app settings/App execution aliases, and enable CoreHost's "wt.exe" alias.)",
};

constexpr message_set japanese{
    .help = uR"(CoreHost %

使い方: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost のコマンドライン設定ツールです。

  --help        このヘルプを表示します。
  --welcome     ウェルカム メッセージを表示します。
  --register    CoreHost を既定のターミナルに設定します。
  --unregister  既定のターミナルをリセットします。
)",
    .welcome = uR"(CoreHost へようこそ！(バージョン %)

CoreHost は Windows conhost のモダンな再実装です。
主な機能:
  - 豊富な仮想端末機能
  - 既定のターミナルとの統合
  - コンパクトで高速なコンソール実装

CoreHost は活発に開発中です。
フィードバックとコントリビューションを歓迎します。

プロジェクト: https://github.com/YexuanXiao/corehost
ドキュメント: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

使用法は "chconfig.exe --help" で確認できます。
"chconfig.exe --register" で CoreHost を既定のターミナルに設定できます。
)",
    .app_aliases_note =
        uR"(Win+X メニューで CoreHost を起動するには、設定アプリ/アプリ/アプリの詳細設定/アプリ実行エイリアスに移動し、CoreHost の "wt.exe" エイリアスを有効にしてください。)",
};

constexpr message_set korean{
    .help = uR"(CoreHost %

사용법: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost 명령줄 구성 도구입니다.

  --help        이 도움말을 표시합니다.
  --welcome     시작 메시지를 표시합니다.
  --register    CoreHost를 기본 터미널로 설정합니다.
  --unregister  기본 터미널을 재설정합니다.
)",
    .welcome = uR"(CoreHost에 오신 것을 환영합니다! (버전 %)

CoreHost는 Windows conhost의 현대적인 재구현입니다.
제공 기능:
  - 풍부한 가상 터미널 기능
  - 기본 터미널 통합
  - 간결하고 빠른 콘솔 구현

CoreHost는 활발히 개발 중입니다.
피드백과 기여를 환영합니다.

프로젝트: https://github.com/YexuanXiao/corehost
문서: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

사용법은 "chconfig.exe --help"를 참조하세요.
"chconfig.exe --register"로 CoreHost를 기본 터미널로 설정할 수 있습니다.
)",
    .app_aliases_note =
        uR"(Win+X 메뉴에서 CoreHost를 시작하려면 설정 앱/앱/고급 앱 설정/앱 실행 별칭으로 이동하여 CoreHost의 "wt.exe" 별칭을 사용하도록 설정하세요.)",
};

constexpr message_set german{
    .help = uR"(CoreHost %

Verwendung: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost-Konfigurationswerkzeug für die Befehlszeile.

  --help        Diese Hilfe anzeigen.
  --welcome     Die Begrüßungsnachricht anzeigen.
  --register    CoreHost als Standardterminal festlegen.
  --unregister  Das Standardterminal zurücksetzen.
)",
    .welcome = uR"(Willkommen bei CoreHost! (Version %)

CoreHost ist eine moderne Neuimplementierung von Windows conhost.
Es bietet:
  - Umfangreiche Funktionen für virtuelle Terminals
  - Integration als Standardterminal
  - Eine kompakte, schnelle Konsolenimplementierung

CoreHost wird aktiv weiterentwickelt.
Feedback und Beiträge sind willkommen.

Projekt: https://github.com/YexuanXiao/corehost
Dokumentation: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Verwenden Sie "chconfig.exe --help" für Nutzungsinformationen.
Verwenden Sie "chconfig.exe --register", um CoreHost als Standardterminal festzulegen.
)",
    .app_aliases_note =
        uR"(Damit das Win+X-Menü CoreHost startet, navigieren Sie zu Einstellungen/Apps/Erweiterte App-Einstellungen/App-Ausführungsaliase und aktivieren Sie den Alias „wt.exe“ von CoreHost.)",
};

constexpr message_set french{
    .help = uR"(CoreHost %

Utilisation : chconfig.exe [--help] [--welcome] [--register] [--unregister]

Outil de configuration en ligne de commande de CoreHost.

  --help        Afficher cette aide.
  --welcome     Afficher le message de bienvenue.
  --register    Définir CoreHost comme terminal par défaut.
  --unregister  Réinitialiser le terminal par défaut.
)",
    .welcome = uR"(Bienvenue dans CoreHost ! (version %)

CoreHost est une réimplémentation moderne de Windows conhost.
Il propose :
  - De riches fonctionnalités de terminal virtuel
  - L’intégration comme terminal par défaut
  - Une implémentation de console compacte et rapide

CoreHost est en développement actif.
Vos retours et contributions sont les bienvenus.

Projet : https://github.com/YexuanXiao/corehost
Documentation : https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Utilisez « chconfig.exe --help » pour afficher l’aide.
Utilisez « chconfig.exe --register » pour définir CoreHost comme terminal par défaut.
)",
    .app_aliases_note =
        uR"(Pour que le menu Win+X lance CoreHost, accédez à Paramètres/Applications/Paramètres avancés des applications/Alias d’exécution d’applications, puis activez l’alias « wt.exe » de CoreHost.)",
};

constexpr message_set spanish{
    .help = uR"(CoreHost %

Uso: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Herramienta de configuración de CoreHost por línea de comandos.

  --help        Muestra esta ayuda.
  --welcome     Muestra el mensaje de bienvenida.
  --register    Establece CoreHost como terminal predeterminado.
  --unregister  Restablece el terminal predeterminado.
)",
    .welcome = uR"(¡Bienvenido a CoreHost! (versión %)

CoreHost es una reimplementación moderna de Windows conhost.
Ofrece:
  - Funciones avanzadas de terminal virtual
  - Integración como terminal predeterminado
  - Una implementación de consola compacta y rápida

CoreHost está en desarrollo activo.
Agradecemos los comentarios y las contribuciones.

Proyecto: https://github.com/YexuanXiao/corehost
Documentación: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Use "chconfig.exe --help" para obtener información de uso.
Use "chconfig.exe --register" para establecer CoreHost como terminal predeterminado.
)",
    .app_aliases_note =
        uR"(Para que el menú Win+X inicie CoreHost, ve a Configuración/Aplicaciones/Configuración avanzada de aplicaciones/Alias de ejecución de aplicaciones y activa el alias "wt.exe" de CoreHost.)",
};

constexpr message_set italian{
    .help = uR"(CoreHost %

Utilizzo: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Strumento di configurazione da riga di comando per CoreHost.

  --help        Mostra questa guida.
  --welcome     Mostra il messaggio di benvenuto.
  --register    Imposta CoreHost come terminale predefinito.
  --unregister  Reimposta il terminale predefinito.
)",
    .welcome = uR"(Benvenuto in CoreHost! (versione %)

CoreHost è una reimplementazione moderna di Windows conhost.
Offre:
  - Funzionalità avanzate del terminale virtuale
  - Integrazione come terminale predefinito
  - Un'implementazione della console compatta e veloce

CoreHost è in sviluppo attivo.
Feedback e contributi sono benvenuti.

Progetto: https://github.com/YexuanXiao/corehost
Documentazione: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Usa "chconfig.exe --help" per le informazioni sull'utilizzo.
Usa "chconfig.exe --register" per impostare CoreHost come terminale predefinito.
)",
    .app_aliases_note =
        uR"(Per fare in modo che il menu Win+X avvii CoreHost, vai a Impostazioni/App/Impostazioni app avanzate/Alias di esecuzione app e abilita l'alias "wt.exe" di CoreHost.)",
};

constexpr message_set portuguese{
    .help = uR"(CoreHost %

Utilização: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Ferramenta de configuração da linha de comandos do CoreHost.

  --help        Mostrar esta ajuda.
  --welcome     Mostrar a mensagem de boas-vindas.
  --register    Definir o CoreHost como terminal predefinido.
  --unregister  Redefinir o terminal predefinido.
)",
    .welcome = uR"(Bem-vindo ao CoreHost! (versão %)

O CoreHost é uma reimplementação moderna do Windows conhost.
Oferece:
  - Funcionalidades avançadas de terminal virtual
  - Integração como terminal predefinido
  - Uma implementação de consola compacta e rápida

O CoreHost está em desenvolvimento ativo.
O feedback e as contribuições são bem-vindos.

Projeto: https://github.com/YexuanXiao/corehost
Documentação: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Utilize "chconfig.exe --help" para informações de utilização.
Utilize "chconfig.exe --register" para definir o CoreHost como terminal predefinido.
)",
    .app_aliases_note =
        uR"(Para que o menu Win+X inicie o CoreHost, acesse Definições/Aplicações/Definições avançadas de aplicações/Aliases de execução de aplicações e ative o alias "wt.exe" do CoreHost.)",
};

constexpr message_set brazilian_portuguese{
    .help = uR"(CoreHost %

Uso: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Ferramenta de configuração de linha de comando do CoreHost.

  --help        Mostra esta ajuda.
  --welcome     Mostra a mensagem de boas-vindas.
  --register    Define o CoreHost como terminal padrão.
  --unregister  Redefinir o terminal padrão.
)",
    .welcome = uR"(Bem-vindo ao CoreHost! (versão %)

O CoreHost é uma reimplementação moderna do Windows conhost.
Ele oferece:
  - Recursos avançados de terminal virtual
  - Integração como terminal padrão
  - Uma implementação de console compacta e rápida

O CoreHost está em desenvolvimento ativo.
Feedback e contribuições são bem-vindos.

Projeto: https://github.com/YexuanXiao/corehost
Documentação: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Use "chconfig.exe --help" para informações de uso.
Use "chconfig.exe --register" para definir o CoreHost como terminal padrão.
)",
    .app_aliases_note =
        uR"(Para que o menu Win+X inicie o CoreHost, acesse Configurações/Aplicativos/Configurações avançadas de aplicativos/Aliases de execução de aplicativos e ative o alias "wt.exe" do CoreHost.)",
};

constexpr message_set russian{
    .help = uR"(CoreHost %

Использование: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Средство настройки CoreHost из командной строки.

  --help        Показать эту справку.
  --welcome     Показать приветственное сообщение.
  --register    Сделать CoreHost терминалом по умолчанию.
  --unregister  Сбросить терминал по умолчанию.
)",
    .welcome = uR"(Добро пожаловать в CoreHost! (версия %)

CoreHost — современная реализация Windows conhost.
Возможности:
  - Богатые возможности виртуального терминала
  - Интеграция в качестве терминала по умолчанию
  - Компактная и быстрая реализация консоли

CoreHost активно развивается.
Отзывы и вклад приветствуются.

Проект: https://github.com/YexuanXiao/corehost
Документация: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Используйте "chconfig.exe --help" для получения справки.
Используйте "chconfig.exe --register", чтобы сделать CoreHost терминалом по умолчанию.
)",
    .app_aliases_note =
        uR"(Чтобы меню Win+X запускало CoreHost, откройте раздел Параметры/Приложения/Дополнительные параметры приложений/Псевдонимы выполнения приложений и включите псевдоним "wt.exe" для CoreHost.)",
};

constexpr message_set polish{
    .help = uR"(CoreHost %

Użycie: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Narzędzie konfiguracji CoreHost z wiersza poleceń.

  --help        Wyświetl tę pomoc.
  --welcome     Wyświetl powitanie.
  --register    Ustaw CoreHost jako terminal domyślny.
  --unregister  Zresetuj terminal domyślny.
)",
    .welcome = uR"(Witamy w CoreHost! (wersja %)

CoreHost to nowoczesna reimplementacja Windows conhost.
Oferuje:
  - Bogate funkcje terminala wirtualnego
  - Integrację z terminalem domyślnym
  - Kompaktową i szybką implementację konsoli

CoreHost jest w aktywnym rozwoju.
Opinie i wkład są mile widziane.

Projekt: https://github.com/YexuanXiao/corehost
Dokumentacja: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Użyj "chconfig.exe --help", aby wyświetlić pomoc.
Użyj "chconfig.exe --register", aby ustawić CoreHost jako terminal domyślny.
)",
    .app_aliases_note =
        uR"(Aby menu Win+X uruchamiało CoreHost, przejdź do Ustawienia/Aplikacje/Zaawansowane ustawienia aplikacji/Aliasy wykonywania aplikacji i włącz alias "wt.exe" dla CoreHost.)",
};

constexpr message_set turkish{
    .help = uR"(CoreHost %

Kullanım: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost komut satırı yapılandırma aracı.

  --help        Bu yardımı göster.
  --welcome     Karşılama iletisini göster.
  --register    CoreHost'u varsayılan terminal yap.
  --unregister  Varsayılan terminali sıfırla.
)",
    .welcome = uR"(CoreHost'a hoş geldiniz! (sürüm %)

CoreHost, Windows conhost'un modern bir yeniden uygulamasıdır.
Şunları sunar:
  - Zengin sanal terminal özellikleri
  - Varsayılan terminal entegrasyonu
  - Kompakt ve hızlı bir konsol uygulaması

CoreHost aktif olarak geliştirilmektedir.
Geri bildirim ve katkılar memnuniyetle karşılanır.

Proje: https://github.com/YexuanXiao/corehost
Belgeler: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Kullanım bilgisi için "chconfig.exe --help" komutunu kullanın.
CoreHost'u varsayılan terminal yapmak için "chconfig.exe --register" komutunu kullanın.
)",
    .app_aliases_note =
        uR"(Win+X menüsünün CoreHost'u başlatması için Ayarlar/Uygulamalar/Gelişmiş uygulama ayarları/Uygulama yürütme diğer adları bölümüne gidin ve CoreHost'un "wt.exe" diğer adını etkinleştirin.)",
};

constexpr message_set dutch{
    .help = uR"(CoreHost %

Gebruik: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost-configuratiehulpmiddel voor de opdrachtregel.

  --help        Deze hulp weergeven.
  --welcome     De welkomstmelding weergeven.
  --register    CoreHost als standaardterminal instellen.
  --unregister  De standaardterminal herstellen.
)",
    .welcome = uR"(Welkom bij CoreHost! (versie %)

CoreHost is een moderne herimplementatie van Windows conhost.
Het biedt:
  - Uitgebreide virtuele terminalfuncties
  - Integratie als standaardterminal
  - Een compacte, snelle console-implementatie

CoreHost wordt actief ontwikkeld.
Feedback en bijdragen zijn welkom.

Project: https://github.com/YexuanXiao/corehost
Documentatie: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Gebruik "chconfig.exe --help" voor gebruiksgegevens.
Gebruik "chconfig.exe --register" om CoreHost als standaardterminal in te stellen.
)",
    .app_aliases_note =
        uR"(Als u wilt dat het Win+X-menu CoreHost start, gaat u naar Instellingen/Apps/Geavanceerde app-instellingen/App-uitvoeringsaliassen en schakelt u de alias "wt.exe" van CoreHost in.)",
};

constexpr message_set hindi{
    .help = uR"(CoreHost %

उपयोग: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost कमांड-लाइन कॉन्फ़िगरेशन टूल।

  --help        यह सहायता दिखाएँ।
  --welcome     स्वागत संदेश दिखाएँ।
  --register    CoreHost को डिफ़ॉल्ट टर्मिनल बनाएँ।
  --unregister  डिफ़ॉल्ट टर्मिनल रीसेट करें।
)",
    .welcome = uR"(CoreHost में आपका स्वागत है! (संस्करण %)

CoreHost Windows conhost का एक आधुनिक पुनःकार्यान्वयन है।
यह प्रदान करता है:
  - समृद्ध वर्चुअल टर्मिनल सुविधाएँ
  - डिफ़ॉल्ट टर्मिनल एकीकरण
  - एक संक्षिप्त और तेज़ कंसोल कार्यान्वयन

CoreHost सक्रिय रूप से विकसित किया जा रहा है।
प्रतिक्रिया और योगदान का स्वागत है।

प्रोजेक्ट: https://github.com/YexuanXiao/corehost
दस्तावेज़: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

उपयोग जानकारी के लिए "chconfig.exe --help" का उपयोग करें।
CoreHost को डिफ़ॉल्ट टर्मिनल बनाने के लिए "chconfig.exe --register" का उपयोग करें।
)",
    .app_aliases_note =
        uR"(Win+X मेनू से CoreHost शुरू करने के लिए, सेटिंग्स/ऐप्स/उन्नत ऐप सेटिंग्स/ऐप निष्पादन उपनाम पर जाएँ और CoreHost का "wt.exe" उपनाम सक्षम करें।)",
};

constexpr message_set bengali{
    .help = uR"(CoreHost %

ব্যবহার: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost কমান্ড-লাইন কনফিগারেশন টুল।

  --help        এই সাহায্য দেখান।
  --welcome     স্বাগত বার্তা দেখান।
  --register    CoreHost-কে ডিফল্ট টার্মিনাল সেট করুন।
  --unregister  ডিফল্ট টার্মিনাল রিসেট করুন।
)",
    .welcome = uR"(CoreHost-এ স্বাগতম! (সংস্করণ %)

CoreHost হলো Windows conhost-এর একটি আধুনিক পুনরায় বাস্তবায়ন।
এটি প্রদান করে:
  - সমৃদ্ধ ভার্চুয়াল টার্মিনাল বৈশিষ্ট্য
  - ডিফল্ট টার্মিনাল ইন্টিগ্রেশন
  - একটি সংক্ষিপ্ত, দ্রুত কনসোল বাস্তবায়ন

CoreHost সক্রিয়ভাবে উন্নত হচ্ছে।
মতামত ও অবদান স্বাগত।

প্রকল্প: https://github.com/YexuanXiao/corehost
ডকুমেন্টেশন: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

ব্যবহারের তথ্যের জন্য "chconfig.exe --help" ব্যবহার করুন।
CoreHost-কে ডিফল্ট টার্মিনাল করতে "chconfig.exe --register" ব্যবহার করুন।
)",
    .app_aliases_note =
        uR"(Win+X মেনু থেকে CoreHost চালু করতে, সেটিংস/অ্যাপস/উন্নত অ্যাপ সেটিংস/অ্যাপ এক্সিকিউশন উপনাম-এ যান এবং CoreHost-এর "wt.exe" উপনাম সক্ষম করুন।)",
};

constexpr message_set arabic{
    .help = uR"(CoreHost %

الاستخدام: chconfig.exe [--help] [--welcome] [--register] [--unregister]

أداة تكوين CoreHost من سطر الأوامر.

  --help        عرض هذه المساعدة.
  --welcome     عرض رسالة الترحيب.
  --register    تعيين CoreHost كطرفية افتراضية.
  --unregister  إعادة تعيين الطرفية الافتراضية.
)",
    .welcome = uR"(مرحبًا بك في CoreHost! (الإصدار %)

CoreHost هي إعادة تنفيذ حديثة لـ Windows conhost.
توفّر:
  - ميزات غنية للطرفية الافتراضية
  - التكامل كطرفية افتراضية
  - تنفيذ مدمج وسريع لوحدة التحكم

يجري تطوير CoreHost بنشاط.
نرحب بالملاحظات والمساهمات.

المشروع: https://github.com/YexuanXiao/corehost
التوثيق: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

استخدم "chconfig.exe --help" للحصول على معلومات الاستخدام.
استخدم "chconfig.exe --register" لتعيين CoreHost كطرفية افتراضية.
)",
    .app_aliases_note =
        uR"(لجعل قائمة Win+X تشغّل CoreHost، انتقل إلى الإعدادات/التطبيقات/إعدادات التطبيقات المتقدمة/أسماء تنفيذ التطبيقات المستعارة، ومكّن الاسم المستعار "wt.exe" الخاص بـ CoreHost.)",
};

constexpr message_set urdu{
    .help = uR"(CoreHost %

استعمال: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost کا کمانڈ لائن کنفیگریشن ٹول۔

  --help        یہ مدد دکھائیں۔
  --welcome     خوش آمدید پیغام دکھائیں۔
  --register    CoreHost کو ڈیفالٹ ٹرمینل بنائیں۔
  --unregister  ڈیفالٹ ٹرمینل ری سیٹ کریں۔
)",
    .welcome = uR"(CoreHost میں خوش آمدید! (ورژن %)

CoreHost Windows conhost کا ایک جدید نفاذ ہے۔
یہ فراہم کرتا ہے:
  - بھرپور ورچوئل ٹرمینل خصوصیات
  - ڈیفالٹ ٹرمینل انٹیگریشن
  - ایک مختصر، تیز کنسول نفاذ

CoreHost فعال طور پر تیار ہو رہا ہے۔
رائے اور تعاون کا خیر مقدم ہے۔

پروجیکٹ: https://github.com/YexuanXiao/corehost
دستاویزات: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

استعمال کی معلومات کے لیے "chconfig.exe --help" استعمال کریں۔
CoreHost کو ڈیفالٹ ٹرمینل بنانے کے لیے "chconfig.exe --register" استعمال کریں۔
)",
    .app_aliases_note =
        uR"(Win+X مینو سے CoreHost شروع کرنے کے لیے، سیٹنگز/ایپس/ایڈوانسڈ ایپ سیٹنگز/ایپ ایگزیکیوشن عرفی نام پر جائیں اور CoreHost کا "wt.exe" عرفی نام فعال کریں۔)",
};

constexpr message_set indonesian{
    .help = uR"(CoreHost %

Penggunaan: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Alat konfigurasi CoreHost untuk baris perintah.

  --help        Tampilkan bantuan ini.
  --welcome     Tampilkan pesan selamat datang.
  --register    Jadikan CoreHost sebagai terminal default.
  --unregister  Setel ulang terminal default.
)",
    .welcome = uR"(Selamat datang di CoreHost! (versi %)

CoreHost adalah implementasi ulang Windows conhost yang modern.
Fitur:
  - Fitur terminal virtual yang lengkap
  - Integrasi terminal default
  - Implementasi konsol yang ringkas dan cepat

CoreHost sedang dikembangkan secara aktif.
Masukan dan kontribusi sangat diterima.

Proyek: https://github.com/YexuanXiao/corehost
Dokumentasi: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Gunakan "chconfig.exe --help" untuk informasi penggunaan.
Gunakan "chconfig.exe --register" untuk menjadikan CoreHost sebagai terminal default.
)",
    .app_aliases_note =
        uR"(Agar menu Win+X menjalankan CoreHost, buka Setelan/Aplikasi/Pengaturan aplikasi lanjutan/Alias eksekusi aplikasi, lalu aktifkan alias "wt.exe" milik CoreHost.)",
};

constexpr message_set vietnamese{
    .help = uR"(CoreHost %

Cách dùng: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Công cụ cấu hình dòng lệnh của CoreHost.

  --help        Hiển thị trợ giúp này.
  --welcome     Hiển thị thông báo chào mừng.
  --register    Đặt CoreHost làm terminal mặc định.
  --unregister  Đặt lại terminal mặc định.
)",
    .welcome = uR"(Chào mừng bạn đến với CoreHost! (phiên bản %)

CoreHost là bản triển khai lại hiện đại của Windows conhost.
Các tính năng:
  - Nhiều tính năng terminal ảo
  - Tích hợp terminal mặc định
  - Bản triển khai console gọn nhẹ, nhanh chóng

CoreHost đang được phát triển tích cực.
Rất mong nhận được phản hồi và đóng góp.

Dự án: https://github.com/YexuanXiao/corehost
Tài liệu: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Dùng "chconfig.exe --help" để biết thêm thông tin sử dụng.
Dùng "chconfig.exe --register" để đặt CoreHost làm terminal mặc định.
)",
    .app_aliases_note =
        uR"(Để menu Win+X khởi chạy CoreHost, hãy đi tới Cài đặt/Ứng dụng/Cài đặt ứng dụng nâng cao/Bí danh thực thi ứng dụng và bật bí danh "wt.exe" của CoreHost.)",
};

constexpr message_set marathi{
    .help = uR"(CoreHost %

वापर: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost कमांड-लाइन कॉन्फिगरेशन साधन.

  --help        ही मदत दाखवा.
  --welcome     स्वागत संदेश दाखवा.
  --register    CoreHost ला डिफॉल्ट टर्मिनल म्हणून सेट करा.
  --unregister  डिफॉल्ट टर्मिनल रीसेट करा.
)",
    .welcome = uR"(CoreHost मध्ये आपले स्वागत आहे! (आवृत्ती %)

CoreHost हे Windows conhost चे आधुनिक पुनर्रचना आहे.
हे प्रदान करते:
  - समृद्ध व्हर्च्युअल टर्मिनल वैशिष्ट्ये
  - डिफॉल्ट टर्मिनल एकत्रीकरण
  - संक्षिप्त आणि वेगवान कन्सोल अंमलबजावणी

CoreHost सक्रियपणे विकसित केले जात आहे.
अभिप्राय आणि योगदानाचे स्वागत आहे.

प्रकल्प: https://github.com/YexuanXiao/corehost
दस्तऐवज: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

वापराच्या माहितीसाठी "chconfig.exe --help" वापरा.
CoreHost ला डिफॉल्ट टर्मिनल करण्यासाठी "chconfig.exe --register" वापरा.
)",
    .app_aliases_note =
        uR"(Win+X मेनूमधून CoreHost सुरू करण्यासाठी, सेटिंग्ज/ॲप्स/प्रगत ॲप सेटिंग्ज/ॲप अंमलबजावणी उपनाम येथे जा आणि CoreHost चा "wt.exe" उपनाम सक्षम करा.)",
};

constexpr message_set telugu{
    .help = uR"(CoreHost %

వినియోగం: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost కమాండ్-లైన్ కాన్ఫిగరేషన్ సాధనం.

  --help        ఈ సహాయాన్ని చూపించు.
  --welcome     స్వాగత సందేశాన్ని చూపించు.
  --register    CoreHostని డిఫాల్ట్ టెర్మినల్గా సెట్ చేయి.
  --unregister  డిఫాల్ట్ టెర్మినల్ను రీసెట్ చేయి.
)",
    .welcome = uR"(CoreHostకి స్వాగతం! (వెర్షన్ %)

CoreHost అనేది Windows conhost యొక్క ఆధునిక పునఃఅమలు.
ఇది అందిస్తుంది:
  - సుసంపన్నమైన వర్చువల్ టెర్మినల్ లక్షణాలు
  - డిఫాల్ట్ టెర్మినల్ ఇంటిగ్రేషన్
  - సంక్షిప్తమైన, వేగవంతమైన కన్సోల్ అమలు

CoreHost చురుకుగా అభివృద్ధి చెందుతోంది.
అభిప్రాయాలు మరియు సహకారాలకు స్వాగతం.

ప్రాజెక్ట్: https://github.com/YexuanXiao/corehost
డాక్యుమెంటేషన్: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

వినియోగ సమాచారం కోసం "chconfig.exe --help" ఉపయోగించండి.
CoreHostని డిఫాల్ట్ టెర్మినల్గా చేయడానికి "chconfig.exe --register" ఉపయోగించండి.
)",
    .app_aliases_note =
        uR"(Win+X మెనూ CoreHostని ప్రారంభించేలా చేయడానికి, సెట్టింగ్‌లు/యాప్‌లు/అధునాతన యాప్ సెట్టింగ్‌లు/యాప్ ఎగ్జిక్యూషన్ అలియాస్‌లు కు వెళ్లి CoreHost యొక్క "wt.exe" అలియాస్‌ను ప్రారంభించండి.)",
};

constexpr message_set tamil{
    .help = uR"(CoreHost %

பயன்பாடு: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost கட்டளைவரி உள்ளமைப்புக் கருவி.

  --help        இந்த உதவியைக் காட்டு.
  --welcome     வரவேற்பு செய்தியைக் காட்டு.
  --register    CoreHost-ஐ இயல்புநிலை முனையமாக அமை.
  --unregister  இயல்புநிலை முனையத்தை மீட்டமை.
)",
    .welcome = uR"(CoreHost-க்கு வரவேற்கிறோம்! (பதிப்பு %)

CoreHost என்பது Windows conhost-இன் நவீன மறுஅமலாக்கம்.
இது வழங்குவது:
  - வளமான மெய்நிகர் முனைய அம்சங்கள்
  - இயல்புநிலை முனைய ஒருங்கிணைப்பு
  - சுருக்கமான, வேகமான கன்சோல் செயலாக்கம்

CoreHost தீவிரமாக உருவாக்கப்பட்டு வருகிறது.
கருத்துக்களும் பங்களிப்புகளும் வரவேற்கப்படுகின்றன.

திட்டம்: https://github.com/YexuanXiao/corehost
ஆவணங்கள்: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

பயன்பாட்டுத் தகவலுக்கு "chconfig.exe --help" பயன்படுத்தவும்.
CoreHost-ஐ இயல்புநிலை முனையமாக அமைக்க "chconfig.exe --register" பயன்படுத்தவும்.
)",
    .app_aliases_note =
        uR"(Win+X மெனு CoreHost-ஐத் தொடங்க அமைப்புகள்/பயன்பாடுகள்/மேம்பட்ட பயன்பாட்டு அமைப்புகள்/பயன்பாட்டு செயலாக்க மாற்றுப்பெயர்கள் என்பதற்குச் சென்று CoreHost-இன் "wt.exe" மாற்றுப்பெயரை இயக்கவும்.)",
};

constexpr message_set gujarati{
    .help = uR"(CoreHost %

વપરાશ: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost કમાન્ડ-લાઇન રૂપરેખાંકન સાધન.

  --help        આ મદદ બતાવો.
  --welcome     સ્વાગત સંદેશ બતાવો.
  --register    CoreHost ને ડિફોલ્ટ ટર્મિનલ તરીકે સેટ કરો.
  --unregister  ડિફોલ્ટ ટર્મિનલ રીસેટ કરો.
)",
    .welcome = uR"(CoreHost માં આપનું સ્વાગત છે! (આવૃત્તિ %)

CoreHost એ Windows conhost નું આધુનિક પુનઃઅમલ છે.
તે પ્રદાન કરે છે:
  - સમૃદ્ધ વર્ચ્યુઅલ ટર્મિનલ સુવિધાઓ
  - ડિફોલ્ટ ટર્મિનલ એકીકરણ
  - સંક્ષિપ્ત, ઝડપી કન્સોલ અમલ

CoreHost સક્રિય રીતે વિકસાવવામાં આવી રહ્યું છે.
પ્રતિસાદ અને યોગદાનનું સ્વાગત છે.

પ્રોજેક્ટ: https://github.com/YexuanXiao/corehost
દસ્તાવેજીકરણ: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

વપરાશની માહિતી માટે "chconfig.exe --help" વાપરો.
CoreHost ને ડિફોલ્ટ ટર્મિનલ બનાવવા "chconfig.exe --register" વાપરો.
)",
    .app_aliases_note =
        uR"(Win+X મેનૂ CoreHost ને શરૂ કરે તે માટે, સેટિંગ્સ/એપ્સ/અદ્યતન એપ સેટિંગ્સ/એપ એક્ઝિક્યુશન ઉપનામો પર જાઓ અને CoreHost નું "wt.exe" ઉપનામ સક્ષમ કરો.)",
};

constexpr message_set punjabi{
    .help = uR"(CoreHost %

ਵਰਤੋਂ: chconfig.exe [--help] [--welcome] [--register] [--unregister]

CoreHost ਕਮਾਂਡ-ਲਾਈਨ ਸੰਰਚਨਾ ਟੂਲ।

  --help        ਇਹ ਮਦਦ ਦਿਖਾਓ।
  --welcome     ਸਵਾਗਤ ਸੁਨੇਹਾ ਦਿਖਾਓ।
  --register    CoreHost ਨੂੰ ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਵਜੋਂ ਸੈੱਟ ਕਰੋ।
  --unregister  ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਰੀਸੈਟ ਕਰੋ।
)",
    .welcome = uR"(CoreHost ਵਿੱਚ ਤੁਹਾਡਾ ਸਵਾਗਤ ਹੈ! (ਵਰਜਨ %)

CoreHost Windows conhost ਦਾ ਆਧੁਨਿਕ ਮੁੜ-ਅਮਲ ਹੈ।
ਇਹ ਪ੍ਰਦਾਨ ਕਰਦਾ ਹੈ:
  - ਸਮ੍ਰਿੱਧ ਵਰਚੂਅਲ ਟਰਮੀਨਲ ਵਿਸ਼ੇਸ਼ਤਾਵਾਂ
  - ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਏਕੀਕਰਣ
  - ਸੰਖੇਪ ਅਤੇ ਤੇਜ਼ ਕੰਸੋਲ ਅਮਲ

CoreHost ਸਰਗਰਮੀ ਨਾਲ ਵਿਕਸਿਤ ਕੀਤਾ ਜਾ ਰਿਹਾ ਹੈ।
ਫੀਡਬੈਕ ਅਤੇ ਯੋਗਦਾਨ ਦਾ ਸਵਾਗਤ ਹੈ।

ਪ੍ਰੋਜੈਕਟ: https://github.com/YexuanXiao/corehost
ਦਸਤਾਵੇਜ਼: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

ਵਰਤੋਂ ਦੀ ਜਾਣਕਾਰੀ ਲਈ "chconfig.exe --help" ਵਰਤੋ।
CoreHost ਨੂੰ ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਬਣਾਉਣ ਲਈ "chconfig.exe --register" ਵਰਤੋ।
)",
    .app_aliases_note =
        uR"(Win+X ਮੀਨੂ CoreHost ਨੂੰ ਸ਼ੁਰੂ ਕਰੇ ਇਸ ਲਈ, ਸੈਟਿੰਗਾਂ/ਐਪਾਂ/ਉੱਨਤ ਐਪ ਸੈਟਿੰਗਾਂ/ਐਪ ਐਗਜ਼ਿਕਿਊਸ਼ਨ ਉਪਨਾਮ 'ਤੇ ਜਾਓ ਅਤੇ CoreHost ਦਾ "wt.exe" ਉਪਨਾਮ ਸਮਰੱਥ ਕਰੋ।)",
};

constexpr message_set persian{
    .help = uR"(CoreHost %

استفاده: chconfig.exe [--help] [--welcome] [--register] [--unregister]

ابزار پیکربندی خط فرمان CoreHost.

  --help        نمایش این راهنما.
  --welcome     نمایش پیام خوش‌آمدگویی.
  --register    تنظیم CoreHost به‌عنوان ترمینال پیش‌فرض.
  --unregister  بازنشانی ترمینال پیش‌فرض.
)",
    .welcome = uR"(به CoreHost خوش آمدید! (نسخه %)

CoreHost یک پیاده‌سازی مدرن از Windows conhost است.
امکانات:
  - قابلیت‌های غنی ترمینال مجازی
  - یکپارچگی با ترمینال پیش‌فرض
  - پیاده‌سازی فشرده و سریع کنسول

CoreHost به‌طور فعال در حال توسعه است.
بازخورد و مشارکت‌ها استقبال می‌شوند.

پروژه: https://github.com/YexuanXiao/corehost
مستندات: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

برای اطلاعات استفاده از "chconfig.exe --help" استفاده کنید.
برای تنظیم CoreHost به‌عنوان ترمینال پیش‌فرض از "chconfig.exe --register" استفاده کنید.
)",
    .app_aliases_note =
        uR"(برای اینکه منوی Win+X برنامه CoreHost را اجرا کند، به تنظیمات/برنامه‌ها/تنظیمات پیشرفته برنامه‌ها/نام‌های مستعار اجرای برنامه بروید و نام مستعار "wt.exe" CoreHost را فعال کنید.)",
};

constexpr message_set pashto{
    .help = uR"(CoreHost %

کارول: chconfig.exe [--help] [--welcome] [--register] [--unregister]

د CoreHost د کمانډ کرښې تنظیماتو وسیله.

  --help        دا مرسته وښایاست.
  --welcome     د ښه راغلاست پیغام وښایاست.
  --register    CoreHost د ډیفالټ ټرمینل په توګه تنظیم کړئ.
  --unregister  ډیفالټ ټرمینل بیا تنظیم کړئ.
)",
    .welcome = uR"(CoreHost ته ښه راغلاست! (نسخه %)

CoreHost د Windows conhost یو عصري بیا پلي کول دی.
دا وړاندې کوي:
  - د مجازي ټرمینل بډایه ځانګړتیاوې
  - د ډیفالټ ټرمینل ادغام
  - یو لنډ او ګړندی کنسول پلي کول

CoreHost په فعاله توګه وده کوي.
بازخورد او مرسته ښه راغلاست.

پروژه: https://github.com/YexuanXiao/corehost
اسناد: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

د کارولو معلوماتو لپاره "chconfig.exe --help" وکاروئ.
CoreHost د ډیفالټ ټرمینل په توګه د تنظیم لپاره "chconfig.exe --register" وکاروئ.
)",
    .app_aliases_note =
        uR"(د دې لپاره چې Win+X مینو CoreHost پیل کړي، تنظیمات/اپلیکیشنونه/پرمخته اپلیکیشن تنظیمات/د اپلیکیشن د اجرا مستعار نومونه ته لاړ شئ او د CoreHost "wt.exe" مستعار نوم فعال کړئ.)",
};

constexpr message_set hausa{
    .help = uR"(CoreHost %

Amfani: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Kayan aikin daidaita CoreHost na layin umarni.

  --help        Nuna wannan taimakon.
  --welcome     Nuna saƙon maraba.
  --register    Saita CoreHost a matsayin Terminal na asali.
  --unregister  Sake saita Terminal na asali.
)",
    .welcome = uR"(Barka da zuwa CoreHost! (siga %)

CoreHost sabon aiwatarwa ne na Windows conhost.
Yana bayarwa:
  - Fasaloli masu yawa na Terminal na ƙira
  - Haɗin kai da Terminal na asali
  - Ƙuntataccen, saurin aiwatarwa na console

Ana haɓaka CoreHost a hankali.
Muna maraba da ra'ayi da gudummawa.

Aikin: https://github.com/YexuanXiao/corehost
Takardu: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Yi amfani da "chconfig.exe --help" don bayanin amfani.
Yi amfani da "chconfig.exe --register" don saita CoreHost a matsayin Terminal na asali.
)",
    .app_aliases_note =
        uR"(Don menu na Win+X ya fara CoreHost, je zuwa Saituna/Aikace-aikace/Saitunan aikace-aikace na ci gaba/Sunayen aiwatar da aikace-aikace, sannan ka kunna sunan "wt.exe" na CoreHost.)",
};

constexpr message_set swahili{
    .help = uR"(CoreHost %

Matumizi: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Zana ya usanidi ya CoreHost ya mstari wa amri.

  --help        Onyesha msaada huu.
  --welcome     Onyesha ujumbe wa karibu.
  --register    Weka CoreHost kama terminal chaguo-msingi.
  --unregister  Weka upya terminal chaguo-msingi.
)",
    .welcome = uR"(Karibu CoreHost! (toleo %)

CoreHost ni utekelezaji wa kisasa wa Windows conhost.
Inatoa:
  - Vipengele tajiri vya terminal pepe
  - Muunganisho wa terminal chaguo-msingi
  - Utekelezaji wa console uliofupishwa na wa haraka

CoreHost inaendelezwa kwa bidii.
Maoni na michango yanakaribishwa.

Mradi: https://github.com/YexuanXiao/corehost
Nyaraka: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Tumia "chconfig.exe --help" kwa maelezo ya matumizi.
Tumia "chconfig.exe --register" kuweka CoreHost kama terminal chaguo-msingi.
)",
    .app_aliases_note =
        uR"(Ili menyu ya Win+X ianzishe CoreHost, nenda kwenye Mipangilio/Programu/Mipangilio ya hali ya juu ya programu/Majina bandia ya utekelezaji wa programu, kisha uwashe jina bandia la "wt.exe" la CoreHost.)",
};

constexpr message_set thai{
    .help = uR"(CoreHost %

การใช้งาน: chconfig.exe [--help] [--welcome] [--register] [--unregister]

เครื่องมือกำหนดค่า CoreHost ผ่านบรรทัดคำสั่ง

  --help        แสดงความช่วยเหลือนี้
  --welcome     แสดงข้อความต้อนรับ
  --register    ตั้ง CoreHost เป็นเทอร์มินัลเริ่มต้น
  --unregister  รีเซ็ตเทอร์มินัลเริ่มต้น
)",
    .welcome = uR"(ยินดีต้อนรับสู่ CoreHost! (เวอร์ชัน %)

CoreHost เป็นการนำ Windows conhost กลับมาใช้งานใหม่ในรูปแบบสมัยใหม่
มีคุณสมบัติ:
  - คุณสมบัติเทอร์มินัลเสมือนที่หลากหลาย
  - การผสานรวมเป็นเทอร์มินัลเริ่มต้น
  - การใช้งานคอนโซลที่กะทัดรัดและรวดเร็ว

CoreHost อยู่ระหว่างการพัฒนาอย่างต่อเนื่อง
ยินดีรับข้อเสนอแนะและการมีส่วนร่วม

โปรเจกต์: https://github.com/YexuanXiao/corehost
เอกสาร: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

ใช้ "chconfig.exe --help" เพื่อดูข้อมูลการใช้งาน
ใช้ "chconfig.exe --register" เพื่อตั้ง CoreHost เป็นเทอร์มินัลเริ่มต้น
)",
    .app_aliases_note =
        uR"(หากต้องการให้เมนู Win+X เริ่ม CoreHost ให้ไปที่ การตั้งค่า/แอป/การตั้งค่าแอปขั้นสูง/นามแฝงการทำงานของแอป แล้วเปิดใช้งานนามแฝง "wt.exe" ของ CoreHost)",
};

constexpr message_set malay{
    .help = uR"(CoreHost %

Penggunaan: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Alat konfigurasi baris perintah CoreHost.

  --help        Tunjukkan bantuan ini.
  --welcome     Tunjukkan mesej aluan.
  --register    Tetapkan CoreHost sebagai terminal lalai.
  --unregister  Tetapkan semula terminal lalai.
)",
    .welcome = uR"(Selamat datang ke CoreHost! (versi %)

CoreHost ialah pelaksanaan semula Windows conhost yang moden.
Ia menyediakan:
  - Ciri terminal maya yang kaya
  - Integrasi terminal lalai
  - Pelaksanaan konsol yang padat dan pantas

CoreHost sedang dibangunkan secara aktif.
Maklum balas dan sumbangan dialu-alukan.

Projek: https://github.com/YexuanXiao/corehost
Dokumentasi: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Gunakan "chconfig.exe --help" untuk maklumat penggunaan.
Gunakan "chconfig.exe --register" untuk menetapkan CoreHost sebagai terminal lalai.
)",
    .app_aliases_note =
        uR"(Untuk menjadikan menu Win+X melancarkan CoreHost, pergi ke Tetapan/Aplikasi/Tetapan aplikasi lanjutan/Alias pelaksanaan aplikasi dan dayakan alias "wt.exe" CoreHost.)",
};

constexpr message_set filipino{
    .help = uR"(CoreHost %

Paggamit: chconfig.exe [--help] [--welcome] [--register] [--unregister]

Tool sa configuration ng CoreHost sa command line.

  --help        Ipakita ang help na ito.
  --welcome     Ipakita ang mensahe ng pagbati.
  --register    Itakda ang CoreHost bilang default na terminal.
  --unregister  I-reset ang default na terminal.
)",
    .welcome = uR"(Maligayang pagdating sa CoreHost! (bersyon %)

Ang CoreHost ay isang modernong muling pagpapatupad ng Windows conhost.
Nagbibigay ito ng:
  - Mayamang mga feature ng virtual terminal
  - Integrasyon bilang default na terminal
  - Kompakto at mabilis na console implementation

Aktibong ginagawa ang CoreHost.
Malugod na tinatanggap ang feedback at kontribusyon.

Proyekto: https://github.com/YexuanXiao/corehost
Dokumentasyon: https://github.com/YexuanXiao/corehost/blob/main/CONFIGURATION.md

Gamitin ang "chconfig.exe --help" para sa impormasyon sa paggamit.
Gamitin ang "chconfig.exe --register" para itakda ang CoreHost bilang default na terminal.
)",
    .app_aliases_note =
        uR"(Upang mailunsad ng menu ng Win+X ang CoreHost, pumunta sa Mga setting/Mga app/Advanced na mga setting ng app/Mga alias sa pagpapatupad ng app at paganahin ang alias na "wt.exe" ng CoreHost.)",
};

const message_set &localized_messages() noexcept
{
    using language = corehost::config::language;

    switch (corehost::localization::current_language())
    {
    case language::simplified_chinese:
        return simplified_chinese;
    case language::traditional_chinese:
        return traditional_chinese;
    case language::english:
        return english;
    case language::japanese:
        return japanese;
    case language::korean:
        return korean;
    case language::german:
        return german;
    case language::french:
        return french;
    case language::spanish:
        return spanish;
    case language::italian:
        return italian;
    case language::portuguese:
        return portuguese;
    case language::brazilian_portuguese:
        return brazilian_portuguese;
    case language::russian:
        return russian;
    case language::polish:
        return polish;
    case language::turkish:
        return turkish;
    case language::dutch:
        return dutch;
    case language::hindi:
        return hindi;
    case language::bengali:
        return bengali;
    case language::arabic:
        return arabic;
    case language::urdu:
        return urdu;
    case language::indonesian:
        return indonesian;
    case language::vietnamese:
        return vietnamese;
    case language::marathi:
        return marathi;
    case language::telugu:
        return telugu;
    case language::tamil:
        return tamil;
    case language::gujarati:
        return gujarati;
    case language::punjabi:
        return punjabi;
    case language::persian:
        return persian;
    case language::pashto:
        return pashto;
    case language::hausa:
        return hausa;
    case language::swahili:
        return swahili;
    case language::thai:
        return thai;
    case language::malay:
        return malay;
    case language::filipino:
        return filipino;
    default:
        return english;
    }
}

void write_console(std::wstring_view text)
{
    const auto output = ::GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written{};
    ::WriteConsoleW(output, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

void write_version()
{
    write_console(COREHOST_WIDEN(COREHOST_VERSION));
}

void write_message(std::u16string_view text)
{
    const auto position = text.find(u'%');
    if (position == std::u16string_view::npos)
    {
        write_console(corehost::utility::as_win32(text));
        return;
    }

    write_console(corehost::utility::as_win32(text.substr(0, position)));
    write_version();
    write_console(corehost::utility::as_win32(text.substr(position + 1)));
}

void write_message_set(std::u16string_view message, std::u16string_view note)
{
    write_message(message);
    write_message(u"\n");
    write_message(note);
    write_message(u"\n");
}

void write_welcome()
{
    const auto &messages = localized_messages();
    write_message_set(messages.welcome, messages.app_aliases_note);
}

void write_help()
{
    const auto &messages = localized_messages();
    write_message_set(messages.help, messages.app_aliases_note);
}

} // namespace chconfig::messages

// clang-format on
