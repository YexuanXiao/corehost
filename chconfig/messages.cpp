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
    .help = uR"(CoreHost 命令行配置工具
v%

用法：chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        显示此帮助。
  --welcome     显示欢迎信息。
  --register    将 CoreHost 设为默认终端。
  --unregister  重置默认终端。
)",
    .welcome = uR"(CoreHost — 全新的现代 Windows 控制台
v%

丰富的虚拟终端支持：27 种 DEC 私有模式和 72 种虚拟终端序列。
基于正确的 Unicode 17 算法，开箱即用地支持高级字形渲染，包括彩色 Emoji 和双向文本。
现代渲染层：基于 D3D12、DComposition 和 DWrite，没有额外的转换层或抽象。
原生：作为 Windows 控制台，直接与应用程序通信，内核是唯一的桥梁。
轻量：核心仅 1 MB，内存和显存占用经过高度优化。
快速：精心设计的数据结构和算法，即使使用 WARP 光栅器也能保持高性能。
丰富的个性化：提供 60 个配置项。
安静：窗口没有焦点且控制台程序不活跃时，不占用 CPU 或 GPU。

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
    .help = uR"(CoreHost 命令列設定工具
v%

用法：chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        顯示此說明。
  --welcome     顯示歡迎訊息。
  --register    將 CoreHost 設為預設終端機。
  --unregister  重設預設終端機。
)",
    .welcome = uR"(CoreHost — 全新的現代 Windows 控制台
v%

豐富的虛擬終端機支援：27 種 DEC 私有模式和 72 種虛擬終端機序列。
基於正確的 Unicode 17 演算法，開箱即用地支援進階字形繪製，包括彩色 Emoji 和雙向文字。
現代渲染層：基於 D3D12、DComposition 和 DWrite，沒有多餘的轉換層或抽象。
原生：作為 Windows 控制台，直接與應用程式通訊，核心是唯一的橋樑。
輕量：核心僅 1 MB，記憶體和視訊記憶體佔用經過高度最佳化。
快速：精心設計的資料結構和演算法，即使使用 WARP 光柵器也能保持高效能。
豐富的個人化：提供 60 個設定項目。
安靜：視窗沒有焦點且主控台程式不活躍時，不佔用 CPU 或 GPU。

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
    .help = uR"(CoreHost command-line configuration tool
v%

Usage: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Show this help.
  --welcome     Show the welcome message.
  --register    Set CoreHost as the default terminal.
  --unregister  Reset the default terminal.
)",
    .welcome = uR"(CoreHost — the new modern Windows console
v%

Rich virtual terminal support: 27 DEC private modes and 72 virtual terminal sequences.
Correct Unicode 17 algorithms provide out-of-the-box advanced glyph rendering, including color Emoji and bidirectional text.
Modern rendering stack: built on D3D12, DComposition, and DWrite, with no extra translation layers or abstractions.
Native: as a Windows console, it communicates directly with applications, with the kernel as the only bridge.
Lightweight: only 1 MB for the core, with highly optimized memory and video memory usage.
Fast: carefully designed data structures and algorithms maintain high performance even with the WARP rasterizer.
Rich personalization: 60 configuration options.
Quiet: uses no CPU or GPU when the window is unfocused and the console application is inactive.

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
    .help = uR"(CoreHost のコマンドライン設定ツールです
v%

使い方: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        このヘルプを表示します。
  --welcome     ウェルカム メッセージを表示します。
  --register    CoreHost を既定のターミナルに設定します。
  --unregister  既定のターミナルをリセットします。
)",
    .welcome = uR"(CoreHost — 新しいモダン Windows コンソール
v%

豊富な仮想端末サポート：27 個の DEC プライベート モードと 72 種類の仮想端末シーケンス。
正しい Unicode 17 アルゴリズムに基づき、カラー Emoji や双方向テキストを含む高度な字形レンダリングをすぐに利用可能。
モダンなレンダリング スタック：D3D12、DComposition、DWrite をベースに、余分な変換層や抽象化なし。
ネイティブ：Windows コンソールとしてアプリケーションと直接通信し、カーネルが唯一の橋渡し役です。
軽量：コアはわずか 1 MB で、メモリとビデオ メモリを高度に最適化。
高速：慎重に設計されたデータ構造とアルゴリズムにより、WARP ラスター化でも高いパフォーマンスを維持。
豊富なカスタマイズ：60 個の構成設定。
静か：ウィンドウが非フォーカスでコンソール アプリが非アクティブのとき、CPU も GPU も使用しません。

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
    .help = uR"(CoreHost 명령줄 구성 도구입니다
v%

사용법: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        이 도움말을 표시합니다.
  --welcome     시작 메시지를 표시합니다.
  --register    CoreHost를 기본 터미널로 설정합니다.
  --unregister  기본 터미널을 재설정합니다.
)",
    .welcome = uR"(CoreHost — 새로운 현대적인 Windows 콘솔
v%

풍부한 가상 터미널 지원: 27개 DEC 전용 모드와 72종 가상 터미널 시퀀스.
올바른 Unicode 17 알고리즘을 기반으로 컬러 Emoji와 양방향 텍스트를 포함한 고급 글리프 렌더링을 기본 제공.
현대적인 렌더링 스택: D3D12, DComposition, DWrite 기반이며 불필요한 변환 계층이나 추상화 없음.
네이티브: Windows 콘솔로서 애플리케이션과 직접 통신하며, 커널이 유일한 다리 역할을 합니다.
경량: 본체는 단 1MB이며 메모리와 비디오 메모리를 적극 최적화.
빠름: 신중하게 설계된 데이터 구조와 알고리즘으로 WARP 래스터라이저에서도 높은 성능 유지.
풍부한 개인 설정: 구성 옵션 60개.
조용함: 창에 포커스가 없고 콘솔 앱이 비활성 상태일 때 CPU와 GPU를 전혀 사용하지 않음.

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
    .help = uR"(CoreHost-Konfigurationswerkzeug für die Befehlszeile
v%

Verwendung: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Diese Hilfe anzeigen.
  --welcome     Die Begrüßungsnachricht anzeigen.
  --register    CoreHost als Standardterminal festlegen.
  --unregister  Das Standardterminal zurücksetzen.
)",
    .welcome = uR"(CoreHost — die neue moderne Windows-Konsole
v%

Umfangreiche virtuelle Terminalunterstützung: 27 DEC-Private-Modi und 72 virtuelle Terminalsequenzen.
Auf korrekten Unicode-17-Algorithmen basierend, mit erweiterter Glyphen-Darstellung einschließlich farbiger Emojis und bidirektionalem Text sofort einsatzbereit.
Moderner Rendering-Stack: auf D3D12, DComposition und DWrite aufgebaut, ohne zusätzliche Übersetzungsschichten oder Abstraktionen.
Nativ: Als Windows-Konsole kommuniziert CoreHost direkt mit Anwendungen; der Kernel ist die einzige Brücke.
Leichtgewichtig: Der Kern umfasst nur 1 MB, mit stark optimierter Speicher- und Videospeichernutzung.
Schnell: Sorgfältig entworfene Datenstrukturen und Algorithmen halten die Leistung auch mit dem WARP-Rasterizer hoch.
Umfangreiche Personalisierung: 60 Konfigurationsoptionen.
Ruhig: Keine CPU- oder GPU-Auslastung, wenn das Fenster nicht fokussiert und die Konsolenanwendung inaktiv ist.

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
    .help = uR"(Outil de configuration en ligne de commande de CoreHost
v%

Utilisation : chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Afficher cette aide.
  --welcome     Afficher le message de bienvenue.
  --register    Définir CoreHost comme terminal par défaut.
  --unregister  Réinitialiser le terminal par défaut.
)",
    .welcome = uR"(CoreHost — la nouvelle console Windows moderne
v%

Prise en charge étendue du terminal virtuel : 27 modes privés DEC et 72 séquences de terminal virtuel.
Des algorithmes Unicode 17 corrects, avec un rendu avancé des glyphes, y compris les emoji en couleur et le texte bidirectionnel, immédiatement disponibles.
Pile de rendu moderne : reposant sur D3D12, DComposition et DWrite, sans couche de traduction ni abstraction supplémentaire.
Natif : en tant que console Windows, il communique directement avec les applications, le noyau étant le seul pont.
Léger : le cœur ne fait que 1 Mo, avec une utilisation hautement optimisée de la mémoire et de la mémoire vidéo.
Rapide : des structures de données et algorithmes soigneusement conçus maintiennent de hautes performances même avec le rasteriseur WARP.
Personnalisation riche : 60 options de configuration.
Silencieux : n’utilise ni CPU ni GPU lorsque la fenêtre n’est pas au premier plan et que l’application console est inactive.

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
    .help = uR"(Herramienta de configuración de CoreHost por línea de comandos
v%

Uso: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Muestra esta ayuda.
  --welcome     Muestra el mensaje de bienvenida.
  --register    Establece CoreHost como terminal predeterminado.
  --unregister  Restablece el terminal predeterminado.
)",
    .welcome = uR"(CoreHost — la nueva consola moderna de Windows
v%

Compatibilidad avanzada con terminal virtual: 27 modos privados DEC y 72 secuencias de terminal virtual.
Algoritmos Unicode 17 correctos que ofrecen renderizado avanzado de glifos, incluidos emoji a color y texto bidireccional, listo para usar.
Pila de renderizado moderna: basada en D3D12, DComposition y DWrite, sin capas de traducción ni abstracciones adicionales.
Nativo: como consola de Windows, se comunica directamente con las aplicaciones y el núcleo es el único puente.
Ligero: el núcleo ocupa solo 1 MB, con un uso altamente optimizado de la memoria y la memoria de vídeo.
Rápido: estructuras de datos y algoritmos cuidadosamente diseñados mantienen un alto rendimiento incluso con el rasterizador WARP.
Personalización avanzada: 60 opciones de configuración.
Silencioso: no usa CPU ni GPU cuando la ventana no tiene el foco y la aplicación de consola está inactiva.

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
    .help = uR"(Strumento di configurazione da riga di comando per CoreHost
v%

Utilizzo: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Mostra questa guida.
  --welcome     Mostra il messaggio di benvenuto.
  --register    Imposta CoreHost come terminale predefinito.
  --unregister  Reimposta il terminale predefinito.
)",
    .welcome = uR"(CoreHost — la nuova console moderna di Windows
v%

Supporto avanzato per terminali virtuali: 27 modalità private DEC e 72 sequenze di terminale virtuale.
Algoritmi Unicode 17 corretti con rendering avanzato dei glifi, inclusi emoji a colori e testo bidirezionale, pronto all'uso.
Stack di rendering moderno: basato su D3D12, DComposition e DWrite, senza livelli di traduzione o astrazioni aggiuntivi.
Nativo: come console Windows, comunica direttamente con le applicazioni e il kernel è l'unico ponte.
Leggero: il nucleo occupa solo 1 MB, con uso altamente ottimizzato di memoria e memoria video.
Veloce: strutture dati e algoritmi progettati con cura mantengono alte prestazioni anche con il rasterizzatore WARP.
Personalizzazione avanzata: 60 opzioni di configurazione.
Silenzioso: non usa CPU o GPU quando la finestra non è attiva e l'applicazione console è inattiva.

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
    .help = uR"(Ferramenta de configuração da linha de comandos do CoreHost
v%

Utilização: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Mostrar esta ajuda.
  --welcome     Mostrar a mensagem de boas-vindas.
  --register    Definir o CoreHost como terminal predefinido.
  --unregister  Redefinir o terminal predefinido.
)",
    .welcome = uR"(CoreHost — a nova consola moderna do Windows
v%

Suporte avançado a terminais virtuais: 27 modos privados DEC e 72 sequências de terminal virtual.
Algoritmos Unicode 17 corretos com renderização avançada de glifos, incluindo emojis a cores e texto bidirecional, prontos a usar.
Pilha de renderização moderna: baseada em D3D12, DComposition e DWrite, sem camadas de tradução ou abstrações adicionais.
Nativo: como consola Windows, comunica diretamente com as aplicações, sendo o núcleo a única ponte.
Leve: o núcleo ocupa apenas 1 MB, com utilização altamente otimizada de memória e memória de vídeo.
Rápido: estruturas de dados e algoritmos cuidadosamente concebidos mantêm um alto desempenho mesmo com o rasterizador WARP.
Personalização avançada: 60 opções de configuração.
Silencioso: não usa CPU nem GPU quando a janela não tem foco e a aplicação de consola está inativa.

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
    .help = uR"(Ferramenta de configuração de linha de comando do CoreHost
v%

Uso: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Mostra esta ajuda.
  --welcome     Mostra a mensagem de boas-vindas.
  --register    Define o CoreHost como terminal padrão.
  --unregister  Redefinir o terminal padrão.
)",
    .welcome = uR"(CoreHost — o novo console moderno do Windows
v%

Suporte avançado a terminais virtuais: 27 modos privados DEC e 72 sequências de terminal virtual.
Algoritmos Unicode 17 corretos com renderização avançada de glifos, incluindo emojis coloridos e texto bidirecional, prontos para uso.
Pilha de renderização moderna: baseada em D3D12, DComposition e DWrite, sem camadas de tradução ou abstrações extras.
Nativo: como console do Windows, comunica-se diretamente com os aplicativos, e o núcleo é a única ponte.
Leve: o núcleo ocupa apenas 1 MB, com uso altamente otimizado de memória e memória de vídeo.
Rápido: estruturas de dados e algoritmos cuidadosamente projetados mantêm alto desempenho mesmo com o rasterizador WARP.
Personalização avançada: 60 opções de configuração.
Silencioso: não usa CPU nem GPU quando a janela não está em foco e o aplicativo de console está inativo.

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
    .help = uR"(Средство настройки CoreHost из командной строки
v%

Использование: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Показать эту справку.
  --welcome     Показать приветственное сообщение.
  --register    Сделать CoreHost терминалом по умолчанию.
  --unregister  Сбросить терминал по умолчанию.
)",
    .welcome = uR"(CoreHost — новая современная консоль Windows
v%

Расширенная поддержка виртуального терминала: 27 частных режимов DEC и 72 последовательности виртуального терминала.
Корректные алгоритмы Unicode 17 с расширенным рендерингом глифов, включая цветные эмодзи и двунаправленный текст, сразу из коробки.
Современный стек рендеринга: на базе D3D12, DComposition и DWrite, без лишних слоёв трансляции и абстракций.
Нативный: как консоль Windows, он напрямую взаимодействует с приложениями, а ядро — единственный мост.
Лёгкий: ядро занимает всего 1 МБ, а использование памяти и видеопамяти тщательно оптимизировано.
Быстрый: продуманные структуры данных и алгоритмы сохраняют высокую производительность даже с растеризатором WARP.
Богатая персонализация: 60 параметров конфигурации.
Тихий: не использует CPU и GPU, когда окно не в фокусе, а консольное приложение неактивно.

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
    .help = uR"(Narzędzie konfiguracji CoreHost z wiersza poleceń
v%

Użycie: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Wyświetl tę pomoc.
  --welcome     Wyświetl powitanie.
  --register    Ustaw CoreHost jako terminal domyślny.
  --unregister  Zresetuj terminal domyślny.
)",
    .welcome = uR"(CoreHost — nowa nowoczesna konsola Windows
v%

Rozbudowane wsparcie terminala wirtualnego: 27 prywatnych trybów DEC i 72 sekwencje terminala wirtualnego.
Prawidłowe algorytmy Unicode 17 i zaawansowane renderowanie glifów, w tym kolorowe emoji i tekst dwukierunkowy, od razu po instalacji.
Nowoczesny stos renderowania: oparty na D3D12, DComposition i DWrite, bez zbędnych warstw translacji i abstrakcji.
Natywny: jako konsola Windows komunikuje się bezpośrednio z aplikacjami, a jądro jest jedynym mostem.
Lekki: rdzeń zajmuje tylko 1 MB, a użycie pamięci i pamięci wideo jest mocno zoptymalizowane.
Szybki: starannie zaprojektowane struktury danych i algorytmy utrzymują wysoką wydajność nawet z rasteryzatorem WARP.
Bogata personalizacja: 60 opcji konfiguracji.
Cichy: nie używa CPU ani GPU, gdy okno nie ma fokusu, a aplikacja konsolowa jest nieaktywna.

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
    .help = uR"(CoreHost komut satırı yapılandırma aracı
v%

Kullanım: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Bu yardımı göster.
  --welcome     Karşılama iletisini göster.
  --register    CoreHost'u varsayılan terminal yap.
  --unregister  Varsayılan terminali sıfırla.
)",
    .welcome = uR"(CoreHost — yeni modern Windows konsolu
v%

Zengin sanal terminal desteği: 27 DEC özel modu ve 72 sanal terminal dizisi.
Doğru Unicode 17 algoritmaları, renkli Emoji ve çift yönlü metin dahil gelişmiş glif oluşturmayı kutudan çıktığı gibi sunar.
Modern işleme yığını: D3D12, DComposition ve DWrite üzerine kurulu; gereksiz çeviri katmanı veya soyutlama yok.
Yerel: bir Windows konsolu olarak uygulamalarla doğrudan iletişim kurar; tek köprü çekirdektir.
Hafif: çekirdek yalnızca 1 MB, bellek ve ekran belleği kullanımı yoğun biçimde optimize edildi.
Hızlı: özenle tasarlanmış veri yapıları ve algoritmalar, WARP rasterleştiricisiyle bile yüksek performansı korur.
Zengin kişiselleştirme: 60 yapılandırma seçeneği.
Sessiz: pencere odaklı değilken ve konsol uygulaması etkin değilken CPU veya GPU kullanmaz.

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
    .help = uR"(CoreHost-configuratiehulpmiddel voor de opdrachtregel
v%

Gebruik: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Deze hulp weergeven.
  --welcome     De welkomstmelding weergeven.
  --register    CoreHost als standaardterminal instellen.
  --unregister  De standaardterminal herstellen.
)",
    .welcome = uR"(CoreHost — de nieuwe moderne Windows-console
v%

Uitgebreide ondersteuning voor virtuele terminals: 27 DEC-privémodi en 72 virtuele terminalreeksen.
Correcte Unicode 17-algoritmen bieden geavanceerde glyph-weergave, inclusief gekleurde emoji's en bidirectionele tekst, direct uit de doos.
Moderne renderingstack: gebouwd op D3D12, DComposition en DWrite, zonder extra vertaallagen of abstracties.
Native: als Windows-console communiceert het rechtstreeks met toepassingen, waarbij de kernel de enige brug is.
Lichtgewicht: de kern is slechts 1 MB, met sterk geoptimaliseerd geheugen- en videogeheugenverbruik.
Snel: zorgvuldig ontworpen datastructuren en algoritmen houden de prestaties hoog, zelfs met de WARP-rasterizer.
Uitgebreide personalisatie: 60 configuratieopties.
Stil: gebruikt geen CPU of GPU wanneer het venster niet actief is en de consoletoepassing inactief is.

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
    .help = uR"(CoreHost कमांड-लाइन कॉन्फ़िगरेशन टूल।
v%

उपयोग: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        यह सहायता दिखाएँ।
  --welcome     स्वागत संदेश दिखाएँ।
  --register    CoreHost को डिफ़ॉल्ट टर्मिनल बनाएँ।
  --unregister  डिफ़ॉल्ट टर्मिनल रीसेट करें।
)",
    .welcome = uR"(CoreHost — नया आधुनिक Windows कंसोल
v%

समृद्ध वर्चुअल टर्मिनल समर्थन: 27 DEC निजी मोड और 72 वर्चुअल टर्मिनल अनुक्रम।
सही Unicode 17 एल्गोरिदम, रंगीन Emoji और द्विदिश पाठ सहित उन्नत ग्लिफ़ रेंडरिंग बिना किसी अतिरिक्त सेटअप के प्रदान करते हैं।
आधुनिक रेंडरिंग स्टैक: D3D12, DComposition और DWrite पर आधारित, बिना अतिरिक्त अनुवाद परतों या अमूर्तनों के।
नेटिव: Windows कंसोल के रूप में यह ऐप्लिकेशन से सीधे संवाद करता है; कर्नेल ही एकमात्र सेतु है।
हल्का: कोर केवल 1 MB है, और मेमोरी व वीडियो मेमोरी के उपयोग को अत्यधिक अनुकूलित किया गया है।
तेज़: सावधानी से डिज़ाइन किए गए डेटा स्ट्रक्चर और एल्गोरिदम WARP रास्टराइज़र के साथ भी उच्च प्रदर्शन बनाए रखते हैं।
समृद्ध वैयक्तिकरण: 60 कॉन्फ़िगरेशन विकल्प।
शांत: जब विंडो फ़ोकस में न हो और कंसोल ऐप निष्क्रिय हो, तब कोई CPU या GPU उपयोग नहीं करता।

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
    .help = uR"(CoreHost কমান্ড-লাইন কনফিগারেশন টুল।
v%

ব্যবহার: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        এই সাহায্য দেখান।
  --welcome     স্বাগত বার্তা দেখান।
  --register    CoreHost-কে ডিফল্ট টার্মিনাল সেট করুন।
  --unregister  ডিফল্ট টার্মিনাল রিসেট করুন।
)",
    .welcome = uR"(CoreHost — নতুন আধুনিক Windows কনসোল
v%

সমৃদ্ধ ভার্চুয়াল টার্মিনাল সমর্থন: 27টি DEC ব্যক্তিগত মোড এবং 72টি ভার্চুয়াল টার্মিনাল ক্রম।
সঠিক Unicode 17 অ্যালগরিদম, রঙিন Emoji ও দ্বিমুখী লেখা সহ উন্নত গ্লিফ রেন্ডারিং বাক্সের বাইরে প্রস্তুত করে।
আধুনিক রেন্ডারিং স্ট্যাক: D3D12, DComposition ও DWrite-ভিত্তিক, অতিরিক্ত অনুবাদ স্তর বা বিমূর্তন ছাড়াই।
নেটিভ: একটি Windows কনসোল হিসেবে এটি সরাসরি অ্যাপ্লিকেশনগুলির সাথে যোগাযোগ করে; কার্নেলই একমাত্র সেতু।
হালকা: কোর মাত্র 1 MB, এবং মেমরি ও ভিডিও মেমোরির ব্যবহার অত্যন্ত অপটিমাইজ করা হয়েছে।
দ্রুত: সতর্কভাবে ডিজাইন করা ডেটা স্ট্রাকচার ও অ্যালগরিদম WARP রাস্টারাইজার সত্ত্বেও উচ্চ পারফরম্যান্স বজায় রাখে।
সমৃদ্ধ ব্যক্তিগতকরণ: 60টি কনফিগারেশন বিকল্প।
নীরব: উইন্ডো ফোকাসে না থাকলে এবং কনসোল অ্যাপ নিষ্ক্রিয় থাকলে কোনো CPU বা GPU ব্যবহার করে না।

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
    .help = uR"(أداة تكوين CoreHost من سطر الأوامر
v%

الاستخدام: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        عرض هذه المساعدة.
  --welcome     عرض رسالة الترحيب.
  --register    تعيين CoreHost كطرفية افتراضية.
  --unregister  إعادة تعيين الطرفية الافتراضية.
)",
    .welcome = uR"(CoreHost — وحدة التحكم الحديثة الجديدة في Windows
v%

دعم غني للطرفيات الافتراضية: 27 وضعًا خاصًا بـ DEC و72 تسلسلًا للطرفية الافتراضية.
توفّر خوارزميات Unicode 17 الصحيحة عرضًا محسّنًا للرموز، بما في ذلك الرموز التعبيرية الملونة والنص ثنائي الاتجاه، بشكل جاهز للاستخدام.
مكدس عرض حديث: مبني على D3D12 وDComposition وDWrite، دون طبقات ترجمة أو تجريدات إضافية.
أصلي: بوصفه وحدة تحكم Windows، يتواصل مباشرة مع التطبيقات، والنواة هي الجسر الوحيد.
خفيف: النواة بحجم 1 MB فقط، مع استخدام محسّن للغاية للذاكرة وذاكرة الفيديو.
سريع: هياكل البيانات والخوارزميات المصممة بعناية تحافظ على أداء عالٍ حتى مع مُنقّط WARP.
تخصيص غني: 60 خيار تكوين.
هادئ: لا يستخدم أي CPU أو GPU عندما لا تكون النافذة في التركيز وتكون تطبيق وحدة التحكم غير نشط.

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
    .help = uR"(CoreHost کا کمانڈ لائن کنفیگریشن ٹول۔
v%

استعمال: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        یہ مدد دکھائیں۔
  --welcome     خوش آمدید پیغام دکھائیں۔
  --register    CoreHost کو ڈیفالٹ ٹرمینل بنائیں۔
  --unregister  ڈیفالٹ ٹرمینل ری سیٹ کریں۔
)",
    .welcome = uR"(CoreHost — نیا جدید Windows کنسول
v%

بھرپور ورچوئل ٹرمینل سپورٹ: 27 DEC نجی موڈز اور 72 ورچوئل ٹرمینل ترتیب۔
درست Unicode 17 الگورتھم، رنگین Emoji اور دو طرفہ متن سمیت جدید گلائف رینڈرنگ فوری طور پر فراہم کرتے ہیں۔
جدید رینڈرنگ اسٹیک: D3D12، DComposition اور DWrite پر مبنی، بغیر اضافی ترجمے کی تہوں یا تجرید کے۔
نیٹو: Windows کنسول کی حیثیت سے یہ ایپلیکیشنز سے براہ راست مواصلت کرتا ہے، اور کرنل ہی واحد پل ہے۔
ہلکا: کور صرف 1 MB ہے، اور میموری و ویڈیو میموری کا استعمال انتہائی بہتر بنایا گیا ہے۔
تیز: احتیاط سے ڈیزائن کردہ ڈیٹا اسٹرکچرز اور الگورتھم WARP راسٹرائزر کے ساتھ بھی اعلیٰ کارکردگی برقرار رکھتے ہیں۔
بھرپور ذاتی نوعیت: 60 کنفیگریشن آپشنز۔
خاموش: جب ونڈو فوکس میں نہ ہو اور کنسول ایپ غیر فعال ہو تو کوئی CPU یا GPU استعمال نہیں کرتا۔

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
    .help = uR"(Alat konfigurasi CoreHost untuk baris perintah
v%

Penggunaan: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Tampilkan bantuan ini.
  --welcome     Tampilkan pesan selamat datang.
  --register    Jadikan CoreHost sebagai terminal default.
  --unregister  Setel ulang terminal default.
)",
    .welcome = uR"(CoreHost — konsol Windows modern yang baru
v%

Dukungan terminal virtual yang kaya: 27 mode pribadi DEC dan 72 urutan terminal virtual.
Algoritma Unicode 17 yang benar menghadirkan rendering glyph canggih, termasuk Emoji berwarna dan teks dua arah, siap pakai.
Tumpukan rendering modern: dibangun di atas D3D12, DComposition, dan DWrite, tanpa lapisan terjemahan atau abstraksi tambahan.
Native: sebagai konsol Windows, ia berkomunikasi langsung dengan aplikasi, dengan kernel sebagai satu-satunya jembatan.
Ringan: inti hanya 1 MB, dengan penggunaan memori dan memori video yang sangat dioptimalkan.
Cepat: struktur data dan algoritma yang dirancang cermat menjaga performa tinggi bahkan dengan rasterizer WARP.
Personalisasi lengkap: 60 opsi konfigurasi.
Senyap: tidak menggunakan CPU atau GPU saat jendela tidak fokus dan aplikasi konsol tidak aktif.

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
    .help = uR"(Công cụ cấu hình dòng lệnh của CoreHost
v%

Cách dùng: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Hiển thị trợ giúp này.
  --welcome     Hiển thị thông báo chào mừng.
  --register    Đặt CoreHost làm terminal mặc định.
  --unregister  Đặt lại terminal mặc định.
)",
    .welcome = uR"(CoreHost — bảng điều khiển Windows hiện đại mới
v%

Hỗ trợ terminal ảo phong phú: 27 chế độ riêng DEC và 72 chuỗi terminal ảo.
Thuật toán Unicode 17 chính xác mang lại kết xuất glyph nâng cao, bao gồm Emoji màu và văn bản hai chiều, sẵn sàng sử dụng.
Ngăn xếp kết xuất hiện đại: xây dựng trên D3D12, DComposition và DWrite, không có lớp dịch hay trừu tượng thừa.
Nguyên bản: là bảng điều khiển Windows, nó giao tiếp trực tiếp với ứng dụng, nhân là cầu nối duy nhất.
Nhẹ: phần lõi chỉ 1 MB, với việc sử dụng bộ nhớ và bộ nhớ video được tối ưu hóa cao.
Nhanh: cấu trúc dữ liệu và thuật toán được thiết kế kỹ lưỡng duy trì hiệu năng cao ngay cả với bộ rasterizer WARP.
Cá nhân hóa phong phú: 60 tùy chọn cấu hình.
Yên tĩnh: không dùng CPU hay GPU khi cửa sổ không được chọn và ứng dụng bảng điều khiển không hoạt động.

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
    .help = uR"(CoreHost कमांड-लाइन कॉन्फिगरेशन साधन
v%

वापर: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        ही मदत दाखवा.
  --welcome     स्वागत संदेश दाखवा.
  --register    CoreHost ला डिफॉल्ट टर्मिनल म्हणून सेट करा.
  --unregister  डिफॉल्ट टर्मिनल रीसेट करा.
)",
    .welcome = uR"(CoreHost — नवीन आधुनिक Windows कन्सोल
v%

समृद्ध व्हर्च्युअल टर्मिनल समर्थन: 27 DEC खाजगी मोड आणि 72 व्हर्च्युअल टर्मिनल अनुक्रम.
योग्य Unicode 17 अल्गोरिदम, रंगीत Emoji आणि द्विदिश मजकूरासह प्रगत ग्लिफ रेंडरिंग तयार वापरासाठी देतात.
आधुनिक रेंडरिंग स्टॅक: D3D12, DComposition आणि DWrite वर आधारित, अतिरिक्त भाषांतर स्तर किंवा अमूर्तता नाहीत.
नेटिव्ह: Windows कन्सोल म्हणून ते ॲप्लिकेशन्सशी थेट संवाद साधते आणि कर्नल हाच एकमेव पूल आहे.
हलका: कोर फक्त 1 MB आहे, आणि मेमरी व व्हिडिओ मेमरीचा वापर अत्यंत अनुकूलित केला आहे.
वेगवान: काळजीपूर्वक डिझाइन केलेली डेटा स्ट्रक्चर आणि अल्गोरिदम WARP रास्टराइझरसहही उच्च कार्यक्षमता राखतात.
समृद्ध वैयक्तिकरण: 60 कॉन्फिगरेशन पर्याय.
शांत: विंडो फोकसमध्ये नसताना आणि कन्सोल ॲप निष्क्रिय असताना कोणताही CPU किंवा GPU वापरत नाही.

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
    .help = uR"(CoreHost కమాండ్-లైన్ కాన్ఫిగరేషన్ సాధనం
v%

వినియోగం: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        ఈ సహాయాన్ని చూపించు.
  --welcome     స్వాగత సందేశాన్ని చూపించు.
  --register    CoreHostని డిఫాల్ట్ టెర్మినల్గా సెట్ చేయి.
  --unregister  డిఫాల్ట్ టెర్మినల్ను రీసెట్ చేయి.
)",
    .welcome = uR"(CoreHost — కొత్త ఆధునిక Windows కన్సోల్
v%

సుసంపన్నమైన వర్చువల్ టెర్మినల్ మద్దతు: 27 DEC ప్రైవేట్ మోడ్‌లు మరియు 72 వర్చువల్ టెర్మినల్ సీక్వెన్స్‌లు.
సరైన Unicode 17 అల్గోరిథమ్‌లు రంగుల Emoji మరియు ద్విదిశ టెక్స్ట్‌తో సహా అధునాతన గ్లిఫ్ రెండరింగ్‌ను వెంటనే అందిస్తాయి.
ఆధునిక రెండరింగ్ స్టాక్: D3D12, DComposition మరియు DWrite ఆధారితం, అదనపు అనువాద పొరలు లేదా నైరూప్యతలు లేవు.
స్థానికం: Windows కన్సోల్‌గా ఇది అప్లికేషన్‌లతో నేరుగా కమ్యూనికేట్ చేస్తుంది; కెర్నల్ మాత్రమే ఏకైక వంతెన.
తేలికైనది: కోర్ కేవలం 1 MB, మెమరీ మరియు వీడియో మెమరీ వినియోగం అత్యంత ఆప్టిమైజ్ చేయబడింది.
వేగవంతం: జాగ్రత్తగా రూపొందించిన డేటా స్ట్రక్చర్లు మరియు అల్గోరిథమ్‌లు WARP రాస్టరైజర్‌తో కూడా అధిక పనితీరును నిలుపుకుంటాయి.
సుసంపన్నమైన వ్యక్తిగతీకరణ: 60 కాన్ఫిగరేషన్ ఎంపికలు.
నిశ్శబ్దం: విండో ఫోకస్‌లో లేనప్పుడు మరియు కన్సోల్ యాప్ నిష్క్రియంగా ఉన్నప్పుడు ఏ CPU లేదా GPUని ఉపయోగించదు.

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
    .help = uR"(CoreHost கட்டளைவரி உள்ளமைப்புக் கருவி
v%

பயன்பாடு: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        இந்த உதவியைக் காட்டு.
  --welcome     வரவேற்பு செய்தியைக் காட்டு.
  --register    CoreHost-ஐ இயல்புநிலை முனையமாக அமை.
  --unregister  இயல்புநிலை முனையத்தை மீட்டமை.
)",
    .welcome = uR"(CoreHost — புதிய நவீன Windows கன்சோல்
v%

வளமான மெய்நிகர் முனைய ஆதரவு: 27 DEC தனிப்பட்ட முறைகள் மற்றும் 72 மெய்நிகர் முனைய வரிசைகள்.
சரியான Unicode 17 வழிமுறைகள் வண்ண Emoji மற்றும் இரு திசை உரையுடன் மேம்பட்ட கிளிஃப் வழங்கலை உடனடியாக வழங்குகின்றன.
நவீன வழங்கல் அடுக்கு: D3D12, DComposition மற்றும் DWrite அடிப்படையில், கூடுதல் மொழிபெயர்ப்பு அடுக்குகள் அல்லது சுருக்கங்கள் இல்லை.
நேட்டிவ்: Windows கன்சோலாக இது பயன்பாடுகளுடன் நேரடியாகத் தொடர்பு கொள்கிறது; கெர்னலே ஒரே பாலம்.
இலகுவானது: மையம் வெறும் 1 MB, நினைவகம் மற்றும் வீடியோ நினைவகப் பயன்பாடு மிகவும் உகந்ததாக்கப்பட்டுள்ளது.
வேகமானது: கவனமாக வடிவமைக்கப்பட்ட தரவுக் கட்டமைப்புகளும் வழிமுறைகளும் WARP ராஸ்டரைசருடன் கூட உயர் செயல்திறனைத் தக்கவைக்கின்றன.
வளமான தனிப்பயனாக்கம்: 60 உள்ளமைப்பு விருப்பங்கள்.
அமைதி: சாளரம் கவனம் பெறாதபோது மற்றும் கன்சோல் பயன்பாடு செயலற்றதாக இருக்கும்போது எந்த CPU அல்லது GPU-வையும் பயன்படுத்தாது.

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
    .help = uR"(CoreHost કમાન્ડ-લાઇન રૂપરેખાંકન સાધન
v%

વપરાશ: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        આ મદદ બતાવો.
  --welcome     સ્વાગત સંદેશ બતાવો.
  --register    CoreHost ને ડિફોલ્ટ ટર્મિનલ તરીકે સેટ કરો.
  --unregister  ડિફોલ્ટ ટર્મિનલ રીસેટ કરો.
)",
    .welcome = uR"(CoreHost — નવું આધુનિક Windows કન્સોલ
v%

સમૃદ્ધ વર્ચ્યુઅલ ટર્મિનલ સપોર્ટ: 27 DEC ખાનગી મોડ્સ અને 72 વર્ચ્યુઅલ ટર્મિનલ ક્રમ.
યોગ્ય Unicode 17 અલ્ગોરિધમ્સ રંગીન Emoji અને દ્વિદિશ લખાણ સહિત અદ્યતન ગ્લિફ રેન્ડરિંગ તરત જ પ્રદાન કરે છે.
આધુનિક રેન્ડરિંગ સ્ટેક: D3D12, DComposition અને DWrite પર આધારિત, વધારાના અનુવાદ સ્તરો કે અમૂર્તતાઓ વિના.
નેટિવ: Windows કન્સોલ તરીકે તે એપ્લિકેશન્સ સાથે સીધું સંચાર કરે છે, અને કર્નલ જ એકમાત્ર પુલ છે.
હલકું: કોર માત્ર 1 MB છે, અને મેમરી તથા વિડિઓ મેમરીનો ઉપયોગ અત્યંત ઑપ્ટિમાઇઝ કરાયો છે.
ઝડપી: કાળજીપૂર્વક ડિઝાઇન કરેલા ડેટા સ્ટ્રક્ચર્સ અને અલ્ગોરિધમ્સ WARP રાસ્ટરાઇઝર સાથે પણ ઉચ્ચ પ્રદર્શન જાળવી રાખે છે.
સમૃદ્ધ વૈયક્તિકરણ: 60 રૂપરેખાંકન વિકલ્પો.
શાંત: વિન્ડો ફોકસમાં ન હોય અને કન્સોલ એપ્લિકેશન નિષ્ક્રિય હોય ત્યારે કોઈ CPU કે GPU વાપરતું નથી.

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
    .help = uR"(CoreHost ਕਮਾਂਡ-ਲਾਈਨ ਸੰਰਚਨਾ ਟੂਲ।
v%

ਵਰਤੋਂ: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        ਇਹ ਮਦਦ ਦਿਖਾਓ।
  --welcome     ਸਵਾਗਤ ਸੁਨੇਹਾ ਦਿਖਾਓ।
  --register    CoreHost ਨੂੰ ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਵਜੋਂ ਸੈੱਟ ਕਰੋ।
  --unregister  ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਰੀਸੈਟ ਕਰੋ।
)",
    .welcome = uR"(CoreHost — ਨਵਾਂ ਆਧੁਨਿਕ Windows ਕੰਸੋਲ
v%

ਸਮ੍ਰਿੱਧ ਵਰਚੂਅਲ ਟਰਮੀਨਲ ਸਹਾਇਤਾ: 27 DEC ਨਿੱਜੀ ਮੋਡ ਅਤੇ 72 ਵਰਚੂਅਲ ਟਰਮੀਨਲ ਕ੍ਰਮ।
ਸਹੀ Unicode 17 ਐਲਗੋਰਿਦਮ ਰੰਗੀਨ Emoji ਅਤੇ ਦੁਵੱਲੇ ਟੈਕਸਟ ਸਮੇਤ ਉੱਨਤ ਗਲਾਈਫ ਰੈਂਡਰਿੰਗ ਤੁਰੰਤ ਪ੍ਰਦਾਨ ਕਰਦੇ ਹਨ।
ਆਧੁਨਿਕ ਰੈਂਡਰਿੰਗ ਸਟੈਕ: D3D12, DComposition ਅਤੇ DWrite 'ਤੇ ਅਧਾਰਤ, ਵਾਧੂ ਅਨੁਵਾਦ ਪਰਤਾਂ ਜਾਂ ਅਮੂਰਤੀਕਰਣ ਤੋਂ ਬਿਨਾਂ।
ਨੇਟਿਵ: Windows ਕੰਸੋਲ ਵਜੋਂ ਇਹ ਐਪਲੀਕੇਸ਼ਨਾਂ ਨਾਲ ਸਿੱਧਾ ਸੰਚਾਰ ਕਰਦਾ ਹੈ, ਅਤੇ ਕਰਨਲ ਹੀ ਇਕਮਾਤਰ ਪੁਲ ਹੈ।
ਹਲਕਾ: ਕੋਰ ਸਿਰਫ਼ 1 MB ਹੈ, ਅਤੇ ਮੈਮੋਰੀ ਤੇ ਵੀਡੀਓ ਮੈਮੋਰੀ ਦੀ ਵਰਤੋਂ ਬਹੁਤ ਅਨੁਕੂਲ ਕੀਤੀ ਗਈ ਹੈ।
ਤੇਜ਼: ਧਿਆਨ ਨਾਲ ਡਿਜ਼ਾਈਨ ਕੀਤੇ ਡੇਟਾ ਸਟ੍ਰਕਚਰ ਅਤੇ ਐਲਗੋਰਿਦਮ WARP ਰਾਸਟਰਾਈਜ਼ਰ ਨਾਲ ਵੀ ਉੱਚ ਕਾਰਗੁਜ਼ਾਰੀ ਬਣਾਈ ਰੱਖਦੇ ਹਨ।
ਸਮ੍ਰਿੱਧ ਵਿਅਕਤੀਗਤਕਰਨ: 60 ਕੌਨਫਿਗਰੇਸ਼ਨ ਵਿਕਲਪ।
ਸ਼ਾਂਤ: ਵਿੰਡੋ ਫੋਕਸ ਵਿੱਚ ਨਾ ਹੋਵੇ ਅਤੇ ਕੰਸੋਲ ਐਪਲੀਕੇਸ਼ਨ ਅਕਿਰਿਆਸ਼ੀਲ ਹੋਵੇ ਤਾਂ ਕੋਈ CPU ਜਾਂ GPU ਵਰਤਦਾ ਨਹੀਂ।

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
    .help = uR"(ابزار پیکربندی خط فرمان CoreHost
v%

استفاده: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        نمایش این راهنما.
  --welcome     نمایش پیام خوش‌آمدگویی.
  --register    تنظیم CoreHost به‌عنوان ترمینال پیش‌فرض.
  --unregister  بازنشانی ترمینال پیش‌فرض.
)",
    .welcome = uR"(CoreHost — کنسول مدرن جدید Windows
v%

پشتیبانی غنی از ترمینال مجازی: 27 حالت خصوصی DEC و 72 دنباله ترمینال مجازی.
الگوریتم‌های صحیح Unicode 17 رندر پیشرفته گلیف‌ها، شامل ایموجی‌های رنگی و متن دوطرفه، را آماده استفاده می‌کنند.
پشته رندر مدرن: بر پایه D3D12، DComposition و DWrite، بدون لایه‌های ترجمه یا انتزاع اضافی.
راستین: به‌عنوان کنسول Windows، مستقیماً با برنامه‌ها ارتباط برقرار می‌کند و هسته تنها پل است.
سبک: هسته فقط 1 MB است و استفاده از حافظه و حافظه ویدئویی به‌شدت بهینه شده است.
سریع: ساختارهای داده و الگوریتم‌های دقیق حتی با رسترکننده WARP عملکرد بالا را حفظ می‌کنند.
شخصی‌سازی غنی: 60 گزینه پیکربندی.
بی‌صدا: زمانی که پنجره فوکوس ندارد و برنامه کنسول غیرفعال است، از CPU یا GPU استفاده نمی‌کند.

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
    .help = uR"(د CoreHost د کمانډ کرښې تنظیماتو وسیله
v%

کارول: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        دا مرسته وښایاست.
  --welcome     د ښه راغلاست پیغام وښایاست.
  --register    CoreHost د ډیفالټ ټرمینل په توګه تنظیم کړئ.
  --unregister  ډیفالټ ټرمینل بیا تنظیم کړئ.
)",
    .welcome = uR"(CoreHost — د Windows نوی عصري کنسول
v%

د مجازي ټرمینل بډایه ملاتړ: 27 د DEC خصوصي حالتونه او 72 د مجازي ټرمینل ترتیبونه.
د Unicode 17 سم الګوریتمونه، په ګډون د رنګین Emoji او دوه اړخیز متن، پرمختللي ګلیف رینډرینګ چمتو کوي.
عصري رینډرینګ سټک: د D3D12، DComposition او DWrite پر ولاړ، پرته له اضافي ژباړې پرتونو یا خلاصون.
اصلي: د Windows کنسول په توګه، دا له اپلیکیشنونو سره مستقیم اړیکه نیسي، او کرنل یوازینی پل دی.
سپک: هسته یوازې 1 MB دی، او د حافظې او ویډیو حافظې کارول ډېر ښه شوي دي.
ګړندی: په احتیاط ډیزاین شوي ډیټا جوړښتونه او الګوریتمونه د WARP راسټرائزر سره هم لوړ فعالیت ساتي.
بډایه شخصي کول: 60 د تنظیماتو اختیارونه.
غلی: کله چې کړکۍ فوکس ونلري او د کنسول اپلیکیشن غیر فعال وي، هیڅ CPU یا GPU نه کاروي.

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
    .help = uR"(Kayan aikin daidaita CoreHost na layin umarni
v%

Amfani: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Nuna wannan taimakon.
  --welcome     Nuna saƙon maraba.
  --register    Saita CoreHost a matsayin Terminal na asali.
  --unregister  Sake saita Terminal na asali.
)",
    .welcome = uR"(CoreHost — sabon salon console na Windows
v%

Babban tallafi ga Terminal na ƙira: 27 DEC masu zaman kansu da 72 jerin Terminal na ƙira.
Daidaitattun algorithms na Unicode 17 suna ba da haɓɓaka glyph rendering, gami da Emoji masu launi da rubutu na bidirectional, nan take.
Tushen rendering na zamani: wanda aka gina a kan D3D12, DComposition da DWrite, ba tare da ƙarin fassarar fassarar ko abstraction ba.
Asali: a matsayin console na Windows, yana sadarwa kai tsaye da aikace-aikace, kuma kernel shi ne kawai gada.
Mai sauƙi: core ɗin 1 MB ne kawai, kuma an inganta amfani da memory da video memory sosai.
Mai sauri: tsarin bayanai da algorithms da aka tsara da hankali suna kiyaye babban aiki har ma da WARP rasterizer.
Keɓantawa mai yawa: zaɓuɓɓukan daidaitawa 60.
Shiru: baya amfani da CPU ko GPU idan taga ba a mayar da hankali ba kuma aikace-aikacen console baya aiki.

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
    .help = uR"(Zana ya usanidi ya CoreHost ya mstari wa amri
v%

Matumizi: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Onyesha msaada huu.
  --welcome     Onyesha ujumbe wa karibu.
  --register    Weka CoreHost kama terminal chaguo-msingi.
  --unregister  Weka upya terminal chaguo-msingi.
)",
    .welcome = uR"(CoreHost — console mpya ya kisasa ya Windows
v%

Usaidizi tajiri wa terminal pepe: modi 27 za faragha za DEC na mifuatano 72 ya terminal pepe.
Algorithimu sahihi za Unicode 17 hutoa uwasilishaji wa glyph wa hali ya juu, ikiwa ni pamoja na Emoji za rangi na maandishi ya pande mbili, tayari.
Rukni la uwasilishaji la kisasa: limejengwa juu ya D3D12, DComposition na DWrite, bila tabaka za ziada za tafsiri au abstractions.
Asili: kama console ya Windows, inawasiliana moja kwa moja na programu, na kernel ndio daraja pekee.
Nyepesi: msingi ni 1 MB tu, na matumizi ya kumbukumbu na kumbukumbu ya video yameboreshwa sana.
Haraka: miundo ya data na algorithimu zilizoundwa kwa uangalifu hudumisha utendaji wa juu hata kwa WARP rasterizer.
Ubinafsishaji tajiri: chaguzi 60 za usanidi.
Kimya: haitumii CPU wala GPU wakati dirisha halina umakini na programu ya console haifanyi kazi.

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
    .help = uR"(เครื่องมือกำหนดค่า CoreHost ผ่านบรรทัดคำสั่ง
v%

การใช้งาน: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        แสดงความช่วยเหลือนี้
  --welcome     แสดงข้อความต้อนรับ
  --register    ตั้ง CoreHost เป็นเทอร์มินัลเริ่มต้น
  --unregister  รีเซ็ตเทอร์มินัลเริ่มต้น
)",
    .welcome = uR"(CoreHost — คอนโซล Windows สมัยใหม่
v%

การรองรับเทอร์มินัลเสมือนที่หลากหลาย: โหมดส่วนตัว DEC 27 โหมด และลำดับเทอร์มินัลเสมือน 72 ลำดับ
อัลกอริทึม Unicode 17 ที่ถูกต้องให้การแสดงผล glyph ขั้นสูง รวมถึง Emoji สีและข้อความสองทิศทาง พร้อมใช้งาน
สแตกการแสดงผลสมัยใหม่: สร้างบน D3D12, DComposition และ DWrite โดยไม่มีชั้นการแปลหรือนามธรรมเพิ่มเติม
เนทีฟ: ในฐานะคอนโซล Windows มันสื่อสารกับแอปพลิเคชันโดยตรง และเคอร์เนลเป็นสะพานเดียว
เบา: แกนหลักมีขนาดเพียง 1 MB และใช้หน่วยความจำและหน่วยความจำวิดีโออย่างเหมาะสมที่สุด
รวดเร็ว: โครงสร้างข้อมูลและอัลกอริทึมที่ออกแบบอย่างพิถีพิถันยังคงประสิทธิภาพสูงแม้ใช้ WARP rasterizer
การปรับแต่งที่หลากหลาย: ตัวเลือกการกำหนดค่า 60 รายการ
เงียบ: ไม่ใช้ CPU หรือ GPU เมื่อหน้าต่างไม่ได้รับโฟกัสและแอปพลิเคชันคอนโซลไม่ทำงาน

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
    .help = uR"(Alat konfigurasi baris perintah CoreHost
v%

Penggunaan: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Tunjukkan bantuan ini.
  --welcome     Tunjukkan mesej aluan.
  --register    Tetapkan CoreHost sebagai terminal lalai.
  --unregister  Tetapkan semula terminal lalai.
)",
    .welcome = uR"(CoreHost — konsol Windows moden baharu
v%

Sokongan terminal maya yang kaya: 27 mod peribadi DEC dan 72 jujukan terminal maya.
Algoritma Unicode 17 yang betul menyediakan rendering glif lanjutan, termasuk Emoji berwarna dan teks dua arah, sedia digunakan.
Timbunan rendering moden: dibina di atas D3D12, DComposition dan DWrite, tanpa lapisan terjemahan atau abstraksi tambahan.
Asli: sebagai konsol Windows, ia berkomunikasi terus dengan aplikasi, dan kernel ialah satu-satunya jambatan.
Ringan: teras hanya 1 MB, dengan penggunaan memori dan memori video yang sangat dioptimumkan.
Pantas: struktur data dan algoritma yang direka dengan teliti mengekalkan prestasi tinggi walaupun dengan rasterizer WARP.
Pemperibadian yang kaya: 60 pilihan konfigurasi.
Senyap: tidak menggunakan CPU atau GPU apabila tetingkap tidak berfokus dan aplikasi konsol tidak aktif.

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
    .help = uR"(Tool sa configuration ng CoreHost sa command line
v%

Paggamit: chconfig.exe [--help] [--welcome] [--register] [--unregister]

  --help        Ipakita ang help na ito.
  --welcome     Ipakita ang mensahe ng pagbati.
  --register    Itakda ang CoreHost bilang default na terminal.
  --unregister  I-reset ang default na terminal.
)",
    .welcome = uR"(CoreHost — ang bagong modernong Windows console
v%

Mayamang suporta sa virtual terminal: 27 DEC private mode at 72 virtual terminal sequence.
Ang tamang Unicode 17 algorithms ay nagbibigay ng advanced na glyph rendering, kasama ang color Emoji at bidirectional text, handa agad.
Modernong rendering stack: binuo sa D3D12, DComposition, at DWrite, nang walang dagdag na translation layer o abstraction.
Native: bilang Windows console, direktang nakikipag-usap ito sa mga application, at ang kernel ang tanging tulay.
Magaan: 1 MB lang ang core, na may lubos na na-optimize na paggamit ng memory at video memory.
Mabilis: ang maingat na dinisenyong data structures at algorithms ay nagpapanatili ng mataas na performance kahit sa WARP rasterizer.
Mayamang personalization: 60 opsyon sa configuration.
Tahimik: hindi gumagamit ng CPU o GPU kapag hindi naka-focus ang window at hindi aktibo ang console application.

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
