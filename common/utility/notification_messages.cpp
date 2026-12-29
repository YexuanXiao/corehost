#include "notification_messages.hpp"

#include <array>

#include <Windows.h>

namespace notification
{

enum class language : std::size_t
{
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

constexpr std::array<elevated_notification_text, 33> elevated_texts{{
    elevated_notification_text{u"执行被安全策略阻止",
                               u"CoreHost 无法为提升权限的进程启动默认终端。诊断报告已写入临时目录。",
                               u"CoreHost 无法为提升权限的进程启动默认终端。请以管理员身份启动终端，然后运行该程序。"},
    elevated_notification_text{
        u"執行被安全性原則封鎖", u"CoreHost 無法為提高權限的處理程序啟動預設終端機。診斷報告已寫入暫存目錄。",
        u"CoreHost 無法為提高權限的處理程序啟動預設終端機。請以系統管理員身分啟動終端機，然後執行程式。"},
    elevated_notification_text{u"Execution blocked by security policy",
                               u"CoreHost cannot start the default terminal for an elevated process. A diagnostic "
                               u"report was written to the temporary directory.",
                               u"CoreHost cannot start the default terminal for an elevated process. Please start the "
                               u"terminal as an administrator and then run the program."},
    elevated_notification_text{
        u"セキュリティ ポリシーにより実行がブロックされました",
        u"CoreHost "
        u"は昇格されたプロセスの既定のターミナルを起動できません。診断レポートが一時ディレクトリに書き込まれました。",
        u"CoreHost "
        u"は昇格されたプロセスの既定のターミナルを起動できません。ターミナルを管理者として起動してから、プログラムを実"
        u"行してください。"},
    elevated_notification_text{u"보안 정책으로 실행이 차단됨",
                               u"CoreHost은(는) 권한이 상승된 프로세스의 기본 터미널을 시작할 수 없습니다. 진단 "
                               u"보고서가 임시 디렉터리에 기록되었습니다.",
                               u"CoreHost은(는) 권한이 상승된 프로세스의 기본 터미널을 시작할 수 없습니다. 터미널을 "
                               u"관리자로 시작한 후 프로그램을 실행하세요."},
    elevated_notification_text{u"Ausführung durch Sicherheitsrichtlinie blockiert",
                               u"CoreHost kann das Standardterminal für einen erhöhten Prozess nicht starten. Ein "
                               u"Diagnosebericht wurde in das temporäre Verzeichnis geschrieben.",
                               u"CoreHost kann das Standardterminal für einen erhöhten Prozess nicht starten. Starten "
                               u"Sie das Terminal als Administrator und führen Sie das Programm dann aus."},
    elevated_notification_text{u"Exécution bloquée par la stratégie de sécurité",
                               u"CoreHost ne peut pas démarrer le terminal par défaut pour un processus élevé. Un "
                               u"rapport de diagnostic a été écrit dans le répertoire temporaire.",
                               u"CoreHost ne peut pas démarrer le terminal par défaut pour un processus élevé. "
                               u"Démarrez le terminal en tant qu’administrateur, puis exécutez le programme."},
    elevated_notification_text{u"Ejecución bloqueada por la directiva de seguridad",
                               u"CoreHost no puede iniciar el terminal predeterminado para un proceso con elevación. "
                               u"Se escribió un informe de diagnóstico en el directorio temporal.",
                               u"CoreHost no puede iniciar el terminal predeterminado para un proceso con elevación. "
                               u"Inicie el terminal como administrador y después ejecute el programa."},
    elevated_notification_text{u"Esecuzione bloccata dai criteri di sicurezza",
                               u"CoreHost non può avviare il terminale predefinito per un processo con privilegi "
                               u"elevati. Un report di diagnostica è stato scritto nella directory temporanea.",
                               u"CoreHost non può avviare il terminale predefinito per un processo con privilegi "
                               u"elevati. Avvia il terminale come amministratore e quindi esegui il programma."},
    elevated_notification_text{u"Execução bloqueada pela política de segurança",
                               u"O CoreHost não pode iniciar o terminal predefinido para um processo elevado. Foi "
                               u"escrito um relatório de diagnóstico na pasta temporária.",
                               u"O CoreHost não pode iniciar o terminal predefinido para um processo elevado. Inicie o "
                               u"terminal como administrador e, em seguida, execute o programa."},
    elevated_notification_text{u"Execução bloqueada pela política de segurança",
                               u"O CoreHost não pode iniciar o terminal padrão para um processo elevado. Um relatório "
                               u"de diagnóstico foi gravado no diretório temporário.",
                               u"O CoreHost não pode iniciar o terminal padrão para um processo elevado. Inicie o "
                               u"terminal como administrador e depois execute o programa."},
    elevated_notification_text{u"Выполнение заблокировано политикой безопасности",
                               u"CoreHost не может запустить терминал по умолчанию для процесса с повышенными правами. "
                               u"Диагностический отчёт записан во временный каталог.",
                               u"CoreHost не может запустить терминал по умолчанию для процесса с повышенными правами. "
                               u"Запустите терминал от имени администратора, а затем запустите программу."},
    elevated_notification_text{u"Wykonanie zablokowane przez zasady zabezpieczeń",
                               u"CoreHost nie może uruchomić terminala domyślnego dla procesu z podwyższonymi "
                               u"uprawnieniami. Raport diagnostyczny został zapisany w katalogu tymczasowym.",
                               u"CoreHost nie może uruchomić terminala domyślnego dla procesu z podwyższonymi "
                               u"uprawnieniami. Uruchom terminal jako administrator, a następnie uruchom program."},
    elevated_notification_text{u"Güvenlik ilkesi tarafından yürütme engellendi",
                               u"CoreHost, yükseltilmiş bir işlem için varsayılan terminali başlatamıyor. Tanılama "
                               u"raporu geçici dizine yazıldı.",
                               u"CoreHost, yükseltilmiş bir işlem için varsayılan terminali başlatamıyor. Terminali "
                               u"yönetici olarak başlatın ve ardından programı çalıştırın."},
    elevated_notification_text{u"Uitvoering geblokkeerd door beveiligingsbeleid",
                               u"CoreHost kan de standaardterminal voor een verhoogd proces niet starten. Er is een "
                               u"diagnostisch rapport naar de tijdelijke map geschreven.",
                               u"CoreHost kan de standaardterminal voor een verhoogd proces niet starten. Start de "
                               u"terminal als administrator en voer het programma daarna uit."},
    elevated_notification_text{
        u"सुरक्षा नीति के कारण निष्पादन ब्लॉक किया गया",
        u"CoreHost उन्नत प्रक्रिया के लिए डिफ़ॉल्ट टर्मिनल शुरू नहीं कर सकता। निदान रिपोर्ट अस्थायी निर्देशिका में लिखी गई है।",
        u"CoreHost उन्नत प्रक्रिया के लिए डिफ़ॉल्ट टर्मिनल शुरू नहीं कर सकता। कृपया टर्मिनल को प्रशासक के रूप में शुरू करें और फिर प्रोग्राम "
        u"चलाएँ।"},
    elevated_notification_text{u"নিরাপত্তা নীতির কারণে সম্পাদন ব্লক করা হয়েছে",
                               u"CoreHost উচ্চতর প্রক্রিয়ার জন্য ডিফল্ট টার্মিনাল চালু করতে পারে না। একটি ডায়াগনস্টিক রিপোর্ট "
                               u"অস্থায়ী ডিরেক্টরিতে লেখা হয়েছে।",
                               u"CoreHost উচ্চতর প্রক্রিয়ার জন্য ডিফল্ট টার্মিনাল চালু করতে পারে না। অনুগ্রহ করে টার্মিনালটি "
                               u"প্রশাসক হিসেবে চালু করুন এবং তারপর প্রোগ্রামটি চালান।"},
    elevated_notification_text{
        u"تم حظر التنفيذ بواسطة سياسة الأمان",
        u"يتعذر على CoreHost بدء الطرفية الافتراضية لعملية مرفوعة. تمت كتابة تقرير تشخيصي في الدليل المؤقت.",
        u"يتعذر على CoreHost بدء الطرفية الافتراضية لعملية مرفوعة. يرجى بدء الطرفية كمسؤول ثم تشغيل البرنامج."},
    elevated_notification_text{u"سیکیورٹی پالیسی کی وجہ سے عملدرآمد مسدود ہے",
                               u"CoreHost بڑھے ہوئے عمل کے لیے ڈیفالٹ ٹرمینل شروع نہیں کر سکتا۔ تشخیصی رپورٹ عارضی "
                               u"ڈائریکٹری میں لکھ دی گئی ہے۔",
                               u"CoreHost بڑھے ہوئے عمل کے لیے ڈیفالٹ ٹرمینل شروع نہیں کر سکتا۔ براہ کرم ٹرمینل کو "
                               u"بطور منتظم شروع کریں اور پھر پروگرام چلائیں۔"},
    elevated_notification_text{u"Eksekusi diblokir oleh kebijakan keamanan",
                               u"CoreHost tidak dapat memulai terminal default untuk proses yang ditingkatkan. Laporan "
                               u"diagnostik telah ditulis ke direktori sementara.",
                               u"CoreHost tidak dapat memulai terminal default untuk proses yang ditingkatkan. Mulai "
                               u"terminal sebagai administrator, lalu jalankan program."},
    elevated_notification_text{u"Thực thi bị chặn bởi chính sách bảo mật",
                               u"CoreHost không thể khởi động terminal mặc định cho tiến trình được nâng quyền. Báo "
                               u"cáo chẩn đoán đã được ghi vào thư mục tạm.",
                               u"CoreHost không thể khởi động terminal mặc định cho tiến trình được nâng quyền. Hãy "
                               u"khởi động terminal với quyền quản trị viên, sau đó chạy chương trình."},
    elevated_notification_text{
        u"सुरक्षा धोरणामुळे अंमलबजावणी अवरोधित",
        u"CoreHost उन्नत प्रक्रियेसाठी डिफॉल्ट टर्मिनल सुरू करू शकत नाही. निदान अहवाल तात्पुरत्या डिरेक्टरीमध्ये लिहिला आहे.",
        u"CoreHost उन्नत प्रक्रियेसाठी डिफॉल्ट टर्मिनल सुरू करू शकत नाही. कृपया टर्मिनल प्रशासक म्हणून सुरू करा आणि नंतर प्रोग्राम "
        u"चालवा."},
    elevated_notification_text{
        u"భద్రతా విధానం కారణంగా అమలు నిలిపివేయబడింది",
        u"CoreHost ఎత్తిన ప్రక్రియ కోసం డిఫాల్ట్ టెర్మినల్ను ప్రారంభించలేదు. డయాగ్నస్టిక్ నివేదిక తాత్కాలిక డైరెక్టరీలో వ్రాయబడింది.",
        u"CoreHost ఎత్తిన ప్రక్రియ కోసం డిఫాల్ట్ టెర్మినల్ను ప్రారంభించలేదు. దయచేసి టెర్మినల్ను నిర్వాహకుడిగా ప్రారంభించి, ఆపై ప్రోగ్రామ్ను అమలు చేయండి."},
    elevated_notification_text{u"பாதுகாப்புக் கொள்கையால் செயலாக்கம் தடுக்கப்பட்டது",
                               u"CoreHost உயர்த்தப்பட்ட செயல்முறைக்கான இயல்புநிலை முனையத்தைத் தொடங்க முடியாது. நோயறிதல் அறிக்கை "
                               u"தற்காலிக கோப்பகத்தில் எழுதப்பட்டுள்ளது.",
                               u"CoreHost உயர்த்தப்பட்ட செயல்முறைக்கான இயல்புநிலை முனையத்தைத் தொடங்க முடியாது. முனையத்தை "
                               u"நிர்வாகியாகத் தொடங்கி, பின்னர் நிரலை இயக்கவும்."},
    elevated_notification_text{
        u"સુરક્ષા નીતિ દ્વારા અમલ અવરોધિત છે",
        u"CoreHost ઉન્નત પ્રક્રિયા માટે ડિફોલ્ટ ટર્મિનલ શરૂ કરી શકતું નથી. નિદાન અહેવાલ કામચલાઉ નિર્દેશિકામાં લખાયેલ છે.",
        u"CoreHost ઉન્નત પ્રક્રિયા માટે ડિફોલ્ટ ટર્મિનલ શરૂ કરી શકતું નથી. કૃપા કરીને ટર્મિનલને વ્યવસ્થાપક તરીકે શરૂ કરો અને પછી પ્રોગ્રામ "
        u"ચલાવો."},
    elevated_notification_text{
        u"ਸੁਰੱਖਿਆ ਨੀਤੀ ਦੁਆਰਾ ਚਲਾਉਣਾ ਬਲੌਕ ਕੀਤਾ ਗਿਆ",
        u"CoreHost ਵਧੇ ਹੋਏ ਪ੍ਰਕਿਰਿਆ ਲਈ ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਸ਼ੁਰੂ ਨਹੀਂ ਕਰ ਸਕਦਾ। ਨਿਦਾਨ ਰਿਪੋਰਟ ਅਸਥਾਈ ਡਾਇਰੈਕਟਰੀ ਵਿੱਚ ਲਿਖੀ ਗਈ ਹੈ।",
        u"CoreHost ਵਧੇ ਹੋਏ ਪ੍ਰਕਿਰਿਆ ਲਈ ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਸ਼ੁਰੂ ਨਹੀਂ ਕਰ ਸਕਦਾ। ਕਿਰਪਾ ਕਰਕੇ ਟਰਮੀਨਲ ਨੂੰ ਪ੍ਰਸ਼ਾਸਕ ਵਜੋਂ ਸ਼ੁਰੂ ਕਰੋ ਅਤੇ ਫਿਰ ਪ੍ਰੋਗਰਾਮ "
        u"ਚਲਾਓ।"},
    elevated_notification_text{u"اجرا توسط خط‌مشی امنیتی مسدود شد",
                               u"CoreHost نمی‌تواند ترمینال پیش‌فرض را برای فرآیند ارتقایافته اجرا کند. گزارش "
                               u"تشخیصی در پوشه موقت نوشته "
                               u"شد.",
                               u"CoreHost نمی‌تواند ترمینال پیش‌فرض را برای فرآیند ارتقایافته اجرا کند. لطفاً "
                               u"ترمینال را به‌عنوان مدیر "
                               u"اجرا کنید و سپس برنامه را اجرا کنید."},
    elevated_notification_text{
        u"د امنیتي پالیسي له امله اجرا بند شو",
        u"CoreHost د لوړ شوي پروسې لپاره ډیفالټ ټرمینل نشي پیل کولی. تشخیصي راپور په موقتي فایلډر کې لیکل شوی.",
        u"CoreHost د لوړ شوي پروسې لپاره ډیفالټ ټرمینل نشي پیل کولی. مهرباني وکړئ ټرمینل د مدیر په توګه پیل کړئ او بیا "
        u"برنامه چل کړئ."},
    elevated_notification_text{u"An toshe aiwatarwa da manufar tsaro",
                               u"CoreHost ba zai iya fara Terminal na asali don tsari mai haɓaka ba. An rubuta rahoton "
                               u"bincike a cikin babban fayil na wucin gadi.",
                               u"CoreHost ba zai iya fara Terminal na asali don tsari mai haɓaka ba. Don Allah fara "
                               u"Terminal a matsayin mai gudanarwa sannan ka gudanar da shirin."},
    elevated_notification_text{u"Utekelezaji umezuiwa na sera ya usalama",
                               u"CoreHost haiwezi kuanzisha terminal chaguo-msingi kwa mchakato ulioinuliwa. Ripoti ya "
                               u"uchunguzi imeandikwa kwenye saraka ya muda.",
                               u"CoreHost haiwezi kuanzisha terminal chaguo-msingi kwa mchakato ulioinuliwa. Tafadhali "
                               u"anza terminal kama msimamizi kisha uendeshe programu."},
    elevated_notification_text{
        u"การดำเนินการถูกบล็อกโดยนโยบายความปลอดภัย",
        u"CoreHost ไม่สามารถเริ่มเทอร์มินัลเริ่มต้นสำหรับโปรเซสที่ยกระดับสิทธิ์ รายงานการวินิจฉัยถูกเขียนไปยังไดเรกทอรีชั่วคราว",
        u"CoreHost ไม่สามารถเริ่มเทอร์มินัลเริ่มต้นสำหรับโปรเซสที่ยกระดับสิทธิ์ โปรดเริ่มเทอร์มินัลในฐานะผู้ดูแลระบบ แล้วรันโปรแกรม"},
    elevated_notification_text{u"Pelaksanaan disekat oleh dasar keselamatan",
                               u"CoreHost tidak dapat memulakan terminal lalai untuk proses yang dinaikkan. Laporan "
                               u"diagnostik telah ditulis ke direktori sementara.",
                               u"CoreHost tidak dapat memulakan terminal lalai untuk proses yang dinaikkan. Sila "
                               u"mulakan terminal sebagai pentadbir dan kemudian jalankan program."},
    elevated_notification_text{
        u"Naharangan ng patakaran sa seguridad ang pagpapatupad",
        u"Hindi maaaring simulan ng CoreHost ang default na terminal para sa isang elevated na proseso. Isang "
        u"diagnostic report ang naisulat sa pansamantalang direktoryo.",
        u"Hindi maaaring simulan ng CoreHost ang default na terminal para sa isang elevated na proseso. Pakisimulan "
        u"ang terminal bilang administrator at pagkatapos ay patakbuhin ang program."},
}};

constexpr std::array<no_terminal_notification_text, 33> no_terminal_texts{{
    no_terminal_notification_text{u"没有可用的终端", u"未找到默认终端应用程序。诊断报告已写入临时目录。",
                                  u"未找到默认终端应用程序。请安装 Windows 终端以恢复默认终端支持。"},
    no_terminal_notification_text{u"沒有可用的終端機", u"找不到預設終端機應用程式。診斷報告已寫入暫存目錄。",
                                  u"找不到預設終端機應用程式。請安裝 Windows 終端機以恢復預設終端機支援。"},
    no_terminal_notification_text{
        u"No terminal available",
        u"No default terminal application was found. A diagnostic report was written to the temporary directory.",
        u"No default terminal application was found. Install Windows Terminal to restore default terminal support."},
    no_terminal_notification_text{
        u"使用可能なターミナルがありません",
        u"既定のターミナル アプリケーションが見つかりませんでした。診断レポートが一時ディレクトリに書き込まれました。",
        u"既定のターミナル アプリケーションが見つかりませんでした。既定のターミナル サポートを復元するには、Windows "
        u"ターミナルをインストールしてください。"},
    no_terminal_notification_text{
        u"사용 가능한 터미널 없음",
        u"기본 터미널 애플리케이션을 찾을 수 없습니다. 진단 보고서가 임시 디렉터리에 기록되었습니다.",
        u"기본 터미널 애플리케이션을 찾을 수 없습니다. 기본 터미널 지원을 복원하려면 Windows 터미널을 설치하세요."},
    no_terminal_notification_text{
        u"Kein Terminal verfügbar",
        u"Keine Standardterminal-App gefunden. Ein Diagnosebericht wurde in das temporäre Verzeichnis geschrieben.",
        u"Keine Standardterminal-App gefunden. Installieren Sie Windows Terminal, um die Standardterminalunterstützung "
        u"wiederherzustellen."},
    no_terminal_notification_text{u"Aucun terminal disponible",
                                  u"Aucune application de terminal par défaut n’a été trouvée. Un rapport de "
                                  u"diagnostic a été écrit dans le répertoire temporaire.",
                                  u"Aucune application de terminal par défaut n’a été trouvée. Installez Windows "
                                  u"Terminal pour restaurer la prise en charge du terminal par défaut."},
    no_terminal_notification_text{u"No hay ningún terminal disponible",
                                  u"No se encontró la aplicación de terminal predeterminada. Se escribió un informe de "
                                  u"diagnóstico en el directorio temporal.",
                                  u"No se encontró la aplicación de terminal predeterminada. Instale Windows Terminal "
                                  u"para restaurar la compatibilidad con el terminal predeterminado."},
    no_terminal_notification_text{u"Nessun terminale disponibile",
                                  u"Non è stata trovata l'applicazione terminale predefinita. Un report di diagnostica "
                                  u"è stato scritto nella directory temporanea.",
                                  u"Non è stata trovata l'applicazione terminale predefinita. Installa Windows "
                                  u"Terminal per ripristinare il supporto del terminale predefinito."},
    no_terminal_notification_text{u"Nenhum terminal disponível",
                                  u"Não foi encontrada nenhuma aplicação de terminal predefinida. Foi escrito um "
                                  u"relatório de diagnóstico na pasta temporária.",
                                  u"Não foi encontrada nenhuma aplicação de terminal predefinida. Instale o Windows "
                                  u"Terminal para restaurar o suporte ao terminal predefinido."},
    no_terminal_notification_text{u"Nenhum terminal disponível",
                                  u"Nenhum aplicativo de terminal padrão foi encontrado. Um relatório de diagnóstico "
                                  u"foi gravado no diretório temporário.",
                                  u"Nenhum aplicativo de terminal padrão foi encontrado. Instale o Windows Terminal "
                                  u"para restaurar o suporte ao terminal padrão."},
    no_terminal_notification_text{
        u"Терминал недоступен",
        u"Приложение терминала по умолчанию не найдено. Диагностический отчёт записан во временный каталог.",
        u"Приложение терминала по умолчанию не найдено. Установите Windows Terminal, чтобы восстановить поддержку "
        u"терминала по умолчанию."},
    no_terminal_notification_text{
        u"Brak dostępnego terminala",
        u"Nie znaleziono domyślnej aplikacji terminala. Raport diagnostyczny został zapisany w katalogu tymczasowym.",
        u"Nie znaleziono domyślnej aplikacji terminala. Zainstaluj Windows Terminal, aby przywrócić obsługę terminala "
        u"domyślnego."},
    no_terminal_notification_text{u"Terminal kullanılamıyor",
                                  u"Varsayılan terminal uygulaması bulunamadı. Tanılama raporu geçici dizine yazıldı.",
                                  u"Varsayılan terminal uygulaması bulunamadı. Varsayılan terminal desteğini geri "
                                  u"yüklemek için Windows Terminal'i yükleyin."},
    no_terminal_notification_text{u"Geen terminal beschikbaar",
                                  u"Er is geen standaardterminaltoepassing gevonden. Er is een diagnostisch rapport "
                                  u"naar de tijdelijke map geschreven.",
                                  u"Er is geen standaardterminaltoepassing gevonden. Installeer Windows Terminal om "
                                  u"ondersteuning voor de standaardterminal te herstellen."},
    no_terminal_notification_text{
        u"कोई टर्मिनल उपलब्ध नहीं", u"कोई डिफ़ॉल्ट टर्मिनल एप्लिकेशन नहीं मिला। निदान रिपोर्ट अस्थायी निर्देशिका में लिखी गई है।",
        u"कोई डिफ़ॉल्ट टर्मिनल एप्लिकेशन नहीं मिला। डिफ़ॉल्ट टर्मिनल समर्थन पुनर्स्थापित करने के लिए Windows Terminal इंस्टॉल करें।"},
    no_terminal_notification_text{
        u"কোনো টার্মিনাল উপলব্ধ নেই",
        u"কোনো ডিফল্ট টার্মিনাল অ্যাপ্লিকেশন পাওয়া যায়নি। একটি ডায়াগনস্টিক রিপোর্ট অস্থায়ী ডিরেক্টরিতে লেখা হয়েছে।",
        u"কোনো ডিফল্ট টার্মিনাল অ্যাপ্লিকেশন পাওয়া যায়নি। ডিফল্ট টার্মিনাল সমর্থন পুনরুদ্ধার করতে Windows Terminal ইনস্টল করুন।"},
    no_terminal_notification_text{
        u"لا توجد طرفية متاحة", u"لم يتم العثور على تطبيق طرفية افتراضية. تمت كتابة تقرير تشخيصي في الدليل المؤقت.",
        u"لم يتم العثور على تطبيق طرفية افتراضية. قم بتثبيت Windows Terminal لاستعادة دعم الطرفية الافتراضية."},
    no_terminal_notification_text{
        u"کوئی ٹرمینل دستیاب نہیں",
        u"کوئی ڈیفالٹ ٹرمینل ایپلیکیشن نہیں ملی۔ تشخیصی رپورٹ عارضی ڈائریکٹری میں لکھ دی گئی ہے۔",
        u"کوئی ڈیفالٹ ٹرمینل ایپلیکیشن نہیں ملی۔ ڈیفالٹ ٹرمینل سپورٹ بحال کرنے کے لیے Windows Terminal انسٹال کریں۔"},
    no_terminal_notification_text{
        u"Tidak ada terminal yang tersedia",
        u"Aplikasi terminal default tidak ditemukan. Laporan diagnostik telah ditulis ke direktori sementara.",
        u"Aplikasi terminal default tidak ditemukan. Instal Windows Terminal untuk memulihkan dukungan terminal "
        u"default."},
    no_terminal_notification_text{
        u"Không có terminal khả dụng",
        u"Không tìm thấy ứng dụng terminal mặc định. Báo cáo chẩn đoán đã được ghi vào thư mục tạm.",
        u"Không tìm thấy ứng dụng terminal mặc định. Hãy cài đặt Windows Terminal để khôi phục hỗ trợ terminal mặc "
        u"định."},
    no_terminal_notification_text{u"कोणतेही टर्मिनल उपलब्ध नाही",
                                  u"कोणतेही डिफॉल्ट टर्मिनल अनुप्रयोग आढळले नाही. निदान अहवाल तात्पुरत्या डिरेक्टरीमध्ये लिहिला आहे.",
                                  u"कोणतेही डिफॉल्ट टर्मिनल अनुप्रयोग आढळले नाही. डिफॉल्ट टर्मिनल समर्थन पुनर्स्थापित करण्यासाठी "
                                  u"Windows Terminal स्थापित करा."},
    no_terminal_notification_text{
        u"టెర్మినల్ అందుబాటులో లేదు", u"డిఫాల్ట్ టెర్మినల్ అప్లికేషన్ కనుగొనబడలేదు. డయాగ్నస్టిక్ నివేదిక తాత్కాలిక డైరెక్టరీలో వ్రాయబడింది.",
        u"డిఫాల్ట్ టెర్మినల్ అప్లికేషన్ కనుగొనబడలేదు. డిఫాల్ట్ టెర్మినల్ మద్దతును పునరుద్ధరించడానికి Windows Terminalని ఇన్స్టాల్ చేయండి."},
    no_terminal_notification_text{
        u"முனையம் கிடைக்கவில்லை", u"இயல்புநிலை முனையப் பயன்பாடு கிடைக்கவில்லை. நோயறிதல் அறிக்கை தற்காலிக கோப்பகத்தில் எழுதப்பட்டுள்ளது.",
        u"இயல்புநிலை முனையப் பயன்பாடு கிடைக்கவில்லை. இயல்புநிலை முனைய ஆதரவை மீட்டமைக்க Windows Terminal-ஐ நிறுவவும்."},
    no_terminal_notification_text{
        u"કોઈ ટર્મિનલ ઉપલબ્ધ નથી", u"કોઈ ડિફોલ્ટ ટર્મિનલ એપ્લિકેશન મળી નથી. નિદાન અહેવાલ કામચલાઉ નિર્દેશિકામાં લખાયેલ છે.",
        u"કોઈ ડિફોલ્ટ ટર્મિનલ એપ્લિકેશન મળી નથી. ડિફોલ્ટ ટર્મિનલ સપોર્ટ પુનઃસ્થાપિત કરવા Windows Terminal ઇન્સ્ટોલ કરો."},
    no_terminal_notification_text{
        u"ਕੋਈ ਟਰਮੀਨਲ ਉਪਲਬਧ ਨਹੀਂ", u"ਕੋਈ ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਐਪਲੀਕੇਸ਼ਨ ਨਹੀਂ ਮਿਲੀ। ਨਿਦਾਨ ਰਿਪੋਰਟ ਅਸਥਾਈ ਡਾਇਰੈਕਟਰੀ ਵਿੱਚ ਲਿਖੀ ਗਈ ਹੈ।",
        u"ਕੋਈ ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਐਪਲੀਕੇਸ਼ਨ ਨਹੀਂ ਮਿਲੀ। ਡਿਫਾਲਟ ਟਰਮੀਨਲ ਸਹਾਇਤਾ ਬਹਾਲ ਕਰਨ ਲਈ Windows Terminal ਇੰਸਟਾਲ ਕਰੋ।"},
    no_terminal_notification_text{u"هیچ ترمینالی در دسترس نیست",
                                  u"برنامه ترمینال پیش‌فرض پیدا نشد. گزارش تشخیصی در پوشه موقت "
                                  u"نوشته "
                                  u"شد.",
                                  u"برنامه ترمینال پیش‌فرض پیدا نشد. برای بازگردانی پشتیبانی ترمینال "
                                  u"پیش‌فرض، "
                                  u"Windows Terminal را نصب کنید."},
    no_terminal_notification_text{
        u"هیڅ ټرمینل شتون نلري", u"د ډیفالټ ټرمینل اپلیکیشن ونه موندل شو. تشخیصي راپور په موقتي فایلډر کې لیکل شوی.",
        u"د ډیفالټ ټرمینل اپلیکیشن ونه موندل شو. د ډیفالټ ټرمینل ملاتړ بیرته راګرځولو لپاره Windows Terminal نصب کړئ."},
    no_terminal_notification_text{
        u"Babu Terminal da ake da shi",
        u"Ba a sami aikace-aikacen Terminal na asali ba. An rubuta rahoton bincike a cikin babban fayil na wucin gadi.",
        u"Ba a sami aikace-aikacen Terminal na asali ba. Sanya Windows Terminal don dawo da tallafin Terminal na "
        u"asali."},
    no_terminal_notification_text{
        u"Hakuna terminal inayopatikana",
        u"Programu ya terminal chaguo-msingi haikupatikana. Ripoti ya uchunguzi imeandikwa kwenye saraka ya muda.",
        u"Programu ya terminal chaguo-msingi haikupatikana. Sakinisha Windows Terminal ili kurejesha usaidizi wa "
        u"terminal chaguo-msingi."},
    no_terminal_notification_text{u"ไม่มีเทอร์มินัลที่ใช้ได้",
                                  u"ไม่พบแอปพลิเคชันเทอร์มินัลเริ่มต้น รายงานการวินิจฉัยถูกเขียนไปยังไดเรกทอรีชั่วคราว",
                                  u"ไม่พบแอปพลิเคชันเทอร์มินัลเริ่มต้น ติดตั้ง Windows Terminal เพื่อคืนค่าการรองรับเทอร์มินัลเริ่มต้น"},
    no_terminal_notification_text{
        u"Tiada terminal tersedia",
        u"Tiada aplikasi terminal lalai ditemui. Laporan diagnostik telah ditulis ke direktori sementara.",
        u"Tiada aplikasi terminal lalai ditemui. Pasang Windows Terminal untuk memulihkan sokongan terminal lalai."},
    no_terminal_notification_text{u"Walang available na terminal",
                                  u"Walang nakitang default na terminal application. Isang diagnostic report ang "
                                  u"naisulat sa pansamantalang direktoryo.",
                                  u"Walang nakitang default na terminal application. I-install ang Windows Terminal "
                                  u"upang maibalik ang suporta sa default na terminal."},
}};

constexpr std::array<launch_failure_notification_text, 33> launch_failure_texts{{
    launch_failure_notification_text{u"无法启动程序：", u"请检查文件是否正确。"},
    launch_failure_notification_text{u"無法啟動程式：", u"請檢查檔案是否正確。"},
    launch_failure_notification_text{u"Failed to start the program:", u"Please check whether the file is correct."},
    launch_failure_notification_text{u"プログラムを起動できませんでした:",
                                     u"ファイルが正しいかどうかを確認してください。"},
    launch_failure_notification_text{u"프로그램을 시작하지 못했습니다:", u"파일이 올바른지 확인하세요."},
    launch_failure_notification_text{u"Programm konnte nicht gestartet werden:",
                                     u"Überprüfen Sie, ob die Datei korrekt ist."},
    launch_failure_notification_text{u"Impossible de démarrer le programme :", u"Vérifiez si le fichier est correct."},
    launch_failure_notification_text{u"No se pudo iniciar el programa:", u"Compruebe si el archivo es correcto."},
    launch_failure_notification_text{u"Impossibile avviare il programma:", u"Verifica che il file sia corretto."},
    launch_failure_notification_text{u"Não foi possível iniciar o programa:", u"Verifique se o ficheiro está correto."},
    launch_failure_notification_text{u"Não foi possível iniciar o programa:", u"Verifique se o arquivo está correto."},
    launch_failure_notification_text{u"Не удалось запустить программу:", u"Проверьте, правильно ли указан файл."},
    launch_failure_notification_text{u"Nie można uruchomić programu:", u"Sprawdź, czy plik jest prawidłowy."},
    launch_failure_notification_text{u"Program başlatılamadı:", u"Dosyanın doğru olup olmadığını denetleyin."},
    launch_failure_notification_text{u"Kan het programma niet starten:", u"Controleer of het bestand correct is."},
    launch_failure_notification_text{u"प्रोग्राम शुरू नहीं हो सका:", u"कृपया जाँचें कि फ़ाइल सही है या नहीं।"},
    launch_failure_notification_text{u"প্রোগ্রাম চালু করা যায়নি:", u"ফাইলটি সঠিক কিনা পরীক্ষা করুন।"},
    launch_failure_notification_text{u"تعذر بدء البرنامج:", u"يرجى التحقق من صحة الملف."},
    launch_failure_notification_text{u"پروگرام شروع نہیں ہو سکا:", u"براہ کرم جانچ کریں کہ فائل درست ہے۔"},
    launch_failure_notification_text{u"Gagal memulai program:", u"Periksa apakah file sudah benar."},
    launch_failure_notification_text{u"Không thể khởi động chương trình:", u"Hãy kiểm tra xem tệp có đúng không."},
    launch_failure_notification_text{u"प्रोग्राम सुरू करता आला नाही:", u"कृपया फाइल योग्य आहे का ते तपासा."},
    launch_failure_notification_text{u"ప్రోగ్రామ్ను ప్రారంభించడం విఫలమైంది:", u"దయచేసి ఫైల్ సరైనదో లేదో తనిఖీ చేయండి."},
    launch_failure_notification_text{u"நிரலைத் தொடங்க முடியவில்லை:", u"கோப்பு சரியானதா எனச் சரிபார்க்கவும்."},
    launch_failure_notification_text{u"પ્રોગ્રામ શરૂ કરી શકાયો નથી:", u"કૃપા કરીને ફાઇલ સાચી છે કે નહીં તે તપાસો."},
    launch_failure_notification_text{u"ਪ੍ਰੋਗਰਾਮ ਸ਼ੁਰੂ ਨਹੀਂ ਹੋ ਸਕਿਆ:", u"ਕਿਰਪਾ ਕਰਕੇ ਜਾਂਚ ਕਰੋ ਕਿ ਫ਼ਾਈਲ ਸਹੀ ਹੈ।"},
    launch_failure_notification_text{u"برنامه اجرا نشد:", u"لطفاً بررسی کنید که فایل درست باشد."},
    launch_failure_notification_text{u"برنامه پیل نشو:", u"مهرباني وکړئ وګورئ چې فایل سم دی."},
    launch_failure_notification_text{u"Ba a iya fara shirin ba:", u"Don Allah a duba ko fayil ɗin daidai ne."},
    launch_failure_notification_text{u"Imeshindwa kuanzisha programu:", u"Tafadhali angalia kama faili ni sahihi."},
    launch_failure_notification_text{u"ไม่สามารถเริ่มโปรแกรม:", u"โปรดตรวจสอบว่าไฟล์ถูกต้อง"},
    launch_failure_notification_text{u"Gagal memulakan program:", u"Sila semak sama ada fail adalah betul."},
    launch_failure_notification_text{u"Nabigong simulan ang program:", u"Pakitingnan kung tama ang file."},
}};

constexpr std::array<not_packaged_notification_text, 33> not_packaged_texts{{
    not_packaged_notification_text{u"CoreHost 未作为包安装",
                                   u"将 CoreHost 设为默认控制台需要安装 CoreHost MSIX 包。请安装该包后重试。"},
    not_packaged_notification_text{u"CoreHost 未以套件形式安裝",
                                   u"將 CoreHost 設為預設主控台需要 CoreHost MSIX 套件。請安裝套件後再試一次。"},
    not_packaged_notification_text{u"CoreHost is not installed as a package",
                                   u"Setting CoreHost as the default console requires the CoreHost MSIX package. "
                                   u"Install the package and try again."},
    not_packaged_notification_text{u"CoreHost はパッケージとしてインストールされていません",
                                   u"CoreHost を既定のコンソールに設定するには、CoreHost MSIX "
                                   u"パッケージが必要です。パッケージをインストールして、もう一度お試しください。"},
    not_packaged_notification_text{u"CoreHost이(가) 패키지로 설치되어 있지 않습니다",
                                   u"CoreHost을(를) 기본 콘솔로 설정하려면 CoreHost MSIX 패키지가 필요합니다. 패키지를 "
                                   u"설치한 후 다시 시도하세요."},
    not_packaged_notification_text{u"CoreHost ist nicht als Paket installiert",
                                   u"Um CoreHost als Standardkonsole festzulegen, ist das CoreHost-MSIX-Paket "
                                   u"erforderlich. Installieren Sie das Paket und versuchen Sie es erneut."},
    not_packaged_notification_text{u"CoreHost n’est pas installé en tant que package",
                                   u"Pour définir CoreHost comme console par défaut, le package MSIX CoreHost est "
                                   u"requis. Installez le package et réessayez."},
    not_packaged_notification_text{u"CoreHost no está instalado como paquete",
                                   u"Para establecer CoreHost como consola predeterminada se requiere el paquete MSIX "
                                   u"de CoreHost. Instale el paquete e inténtelo de nuevo."},
    not_packaged_notification_text{u"CoreHost non è installato come pacchetto",
                                   u"Per impostare CoreHost come console predefinita è necessario il pacchetto MSIX di "
                                   u"CoreHost. Installa il pacchetto e riprova."},
    not_packaged_notification_text{u"O CoreHost não está instalado como pacote",
                                   u"Para definir o CoreHost como consola predefinida, é necessário o pacote MSIX do "
                                   u"CoreHost. Instale o pacote e tente novamente."},
    not_packaged_notification_text{u"O CoreHost não está instalado como pacote",
                                   u"Para definir o CoreHost como console padrão, é necessário o pacote MSIX do "
                                   u"CoreHost. Instale o pacote e tente novamente."},
    not_packaged_notification_text{u"CoreHost не установлен как пакет",
                                   u"Для назначения CoreHost консолью по умолчанию требуется пакет MSIX CoreHost. "
                                   u"Установите пакет и повторите попытку."},
    not_packaged_notification_text{u"CoreHost nie jest zainstalowany jako pakiet",
                                   u"Aby ustawić CoreHost jako konsolę domyślną, wymagany jest pakiet MSIX CoreHost. "
                                   u"Zainstaluj pakiet i spróbuj ponownie."},
    not_packaged_notification_text{
        u"CoreHost paket olarak yüklü değil",
        u"CoreHost'u varsayılan konsol yapmak için CoreHost MSIX paketi gerekir. Paketi yükleyip yeniden deneyin."},
    not_packaged_notification_text{u"CoreHost is niet als pakket geïnstalleerd",
                                   u"Om CoreHost als standaardconsole in te stellen, is het CoreHost MSIX-pakket "
                                   u"vereist. Installeer het pakket en probeer het opnieuw."},
    not_packaged_notification_text{
        u"CoreHost पैकेज के रूप में इंस्टॉल नहीं है",
        u"CoreHost को डिफ़ॉल्ट कंसोल बनाने के लिए CoreHost MSIX पैकेज आवश्यक है। पैकेज इंस्टॉल करें और फिर से प्रयास करें।"},
    not_packaged_notification_text{
        u"CoreHost একটি প্যাকেজ হিসেবে ইনস্টল করা নেই",
        u"CoreHost-কে ডিফল্ট কনসোল করতে CoreHost MSIX প্যাকেজ প্রয়োজন। প্যাকেজটি ইনস্টল করুন এবং আবার চেষ্টা করুন।"},
    not_packaged_notification_text{
        u"CoreHost غير مثبت كحزمة",
        u"يتطلب تعيين CoreHost كوحدة تحكم افتراضية حزمة CoreHost MSIX. قم بتثبيت الحزمة وحاول مرة أخرى."},
    not_packaged_notification_text{
        u"CoreHost بطور پیکج انسٹال نہیں ہے",
        u"CoreHost کو ڈیفالٹ کنسول بنانے کے لیے CoreHost MSIX پیکج درکار ہے۔ پیکج انسٹال کریں اور دوبارہ کوشش کریں۔"},
    not_packaged_notification_text{u"CoreHost tidak diinstal sebagai paket",
                                   u"Untuk menetapkan CoreHost sebagai konsol default, diperlukan paket CoreHost MSIX. "
                                   u"Instal paket tersebut lalu coba lagi."},
    not_packaged_notification_text{
        u"CoreHost chưa được cài đặt dưới dạng gói",
        u"Để đặt CoreHost làm bảng điều khiển mặc định cần có gói CoreHost MSIX. Hãy cài đặt gói rồi thử lại."},
    not_packaged_notification_text{
        u"CoreHost पॅकेज म्हणून स्थापित नाही",
        u"CoreHost ला डिफॉल्ट कन्सोल म्हणून सेट करण्यासाठी CoreHost MSIX पॅकेज आवश्यक आहे. पॅकेज स्थापित करा आणि पुन्हा प्रयत्न करा."},
    not_packaged_notification_text{
        u"CoreHost ప్యాకేజీగా ఇన్స్టాల్ కాలేదు",
        u"CoreHostను డిఫాల్ట్ కన్సోల్గా సెట్ చేయడానికి CoreHost MSIX ప్యాకేజీ అవసరం. ప్యాకేజీని ఇన్స్టాల్ చేసి మళ్లీ ప్రయత్నించండి."},
    not_packaged_notification_text{
        u"CoreHost ஒரு தொகுப்பாக நிறுவப்படவில்லை",
        u"CoreHost-ஐ இயல்புநிலை கன்சோலாக அமைக்க CoreHost MSIX தொகுப்பு தேவை. தொகுப்பை நிறுவி மீண்டும் முயற்சிக்கவும்."},
    not_packaged_notification_text{
        u"CoreHost પેકેજ તરીકે ઇન્સ્ટોલ કરેલ નથી",
        u"CoreHost ને ડિફોલ્ટ કન્સોલ બનાવવા માટે CoreHost MSIX પેકેજ જરૂરી છે. પેકેજ ઇન્સ્ટોલ કરો અને ફરી પ્રયાસ કરો."},
    not_packaged_notification_text{
        u"CoreHost ਪੈਕੇਜ ਵਜੋਂ ਇੰਸਟਾਲ ਨਹੀਂ ਹੈ",
        u"CoreHost ਨੂੰ ਡਿਫਾਲਟ ਕੰਸੋਲ ਬਣਾਉਣ ਲਈ CoreHost MSIX ਪੈਕੇਜ ਦੀ ਲੋੜ ਹੈ। ਪੈਕੇਜ ਇੰਸਟਾਲ ਕਰੋ ਅਤੇ ਦੁਬਾਰਾ ਕੋਸ਼ਿਸ਼ ਕਰੋ।"},
    not_packaged_notification_text{u"CoreHost به‌صورت بسته نصب نشده است",
                                   u"برای تنظیم CoreHost به‌عنوان کنسول پیش‌فرض، بسته MSIX CoreHost لازم است. "
                                   u"بسته "
                                   u"را نصب کنید و دوباره تلاش کنید."},
    not_packaged_notification_text{u"CoreHost د بستې په توګه نصب نه دی",
                                   u"CoreHost د ډیفالټ کنسول په توګه تنظیمولو لپاره CoreHost MSIX بسته ته اړتیا ده. "
                                   u"بسته نصب کړئ او بیا هڅه وکړئ."},
    not_packaged_notification_text{u"Ba a sanya CoreHost a matsayin kunshi ba",
                                   u"Saita CoreHost a matsayin console na asali yana buƙatar kunshin CoreHost MSIX. "
                                   u"Sanya kunshin sannan a sake gwadawa."},
    not_packaged_notification_text{u"CoreHost haijasakinishwa kama kifurushi",
                                   u"Kuweka CoreHost kama konsoli chaguo-msingi kunahitaji kifurushi cha CoreHost "
                                   u"MSIX. Sakinisha kifurushi na ujaribu tena."},
    not_packaged_notification_text{u"CoreHost ไม่ได้ติดตั้งเป็นแพ็กเกจ",
                                   u"การตั้ง CoreHost เป็นคอนโซลเริ่มต้นต้องใช้แพ็กเกจ CoreHost MSIX ติดตั้งแพ็กเกจแล้วลองอีกครั้ง"},
    not_packaged_notification_text{
        u"CoreHost tidak dipasang sebagai pakej",
        u"Untuk menetapkan CoreHost sebagai konsol lalai, pakej CoreHost MSIX diperlukan. Pasang pakej dan cuba lagi."},
    not_packaged_notification_text{u"Hindi naka-install ang CoreHost bilang package",
                                   u"Upang itakda ang CoreHost bilang default na console, kailangan ang CoreHost MSIX "
                                   u"package. I-install ang package at subukang muli."},
}};

constexpr std::array<win32::u16cstring_view, 33> open_report_texts{{
    u"打开报告",        u"開啟報告",          u"Open report",     u"レポートを開く", u"보고서 열기",
    u"Bericht öffnen",  u"Ouvrir le rapport", u"Abrir informe",   u"Apri report",    u"Abrir relatório",
    u"Abrir relatório", u"Открыть отчёт",     u"Otwórz raport",   u"Raporu aç",      u"Rapport openen",
    u"रिपोर्ट खोलें",      u"রিপোর্ট খুলুন",        u"فتح التقرير",     u"رپورٹ کھولیں",   u"Buka laporan",
    u"Mở báo cáo",      u"अहवाल उघडा",        u"నివేదికను తెరవండి",    u"அறிக்கையைத் திற",  u"અહેવાલ ખોલો",
    u"ਰਿਪੋਰਟ ਖੋਲ੍ਹੋ",       u"باز کردن گزارش",    u"راپور خلاص کړئ",  u"Buɗe rahoto",    u"Fungua ripoti",
    u"เปิดรายงาน",       u"Buka laporan",      u"Buksan ang ulat",
}};

constexpr std::array<win32::u16cstring_view, 33> install_terminal_texts{{
    u"安装终端",
    u"安裝終端機",
    u"Install Terminal",
    u"ターミナルをインストール",
    u"터미널 설치",
    u"Terminal installieren",
    u"Installer Terminal",
    u"Instalar Terminal",
    u"Installa Terminal",
    u"Instalar Terminal",
    u"Instalar Terminal",
    u"Установить терминал",
    u"Zainstaluj Terminal",
    u"Terminali yükle",
    u"Terminal installeren",
    u"टर्मिनल इंस्टॉल करें",
    u"টার্মিনাল ইনস্টল করুন",
    u"تثبيت الطرفية",
    u"ٹرمینل انسٹال کریں",
    u"Instal Terminal",
    u"Cài đặt Terminal",
    u"टर्मिनल स्थापित करा",
    u"టెర్మినల్ను ఇన్స్టాల్ చేయండి",
    u"முனையத்தை நிறுவு",
    u"ટર્મિનલ ઇન્સ્ટોલ કરો",
    u"ਟਰਮੀਨਲ ਇੰਸਟਾਲ ਕਰੋ",
    u"نصب Terminal",
    u"Terminal نصب کړئ",
    u"Sanya Terminal",
    u"Sakinisha Terminal",
    u"ติดตั้ง Terminal",
    u"Pasang Terminal",
    u"I-install ang Terminal",
}};

language current_language() noexcept
{
    const auto language_id = ::GetUserDefaultUILanguage();

    switch (PRIMARYLANGID(language_id))
    {
    case LANG_CHINESE: {
        const auto sublanguage = SUBLANGID(language_id);
        return sublanguage == SUBLANG_CHINESE_TRADITIONAL || sublanguage == SUBLANG_CHINESE_HONGKONG ||
                       sublanguage == SUBLANG_CHINESE_MACAU
                   ? language::traditional_chinese
                   : language::simplified_chinese;
    }
    case LANG_ENGLISH:
        return language::english;
    case LANG_JAPANESE:
        return language::japanese;
    case LANG_KOREAN:
        return language::korean;
    case LANG_GERMAN:
        return language::german;
    case LANG_FRENCH:
        return language::french;
    case LANG_SPANISH:
        return language::spanish;
    case LANG_ITALIAN:
        return language::italian;
    case LANG_PORTUGUESE:
        return SUBLANGID(language_id) == SUBLANG_PORTUGUESE_BRAZILIAN ? language::brazilian_portuguese
                                                                      : language::portuguese;
    case LANG_RUSSIAN:
        return language::russian;
    case LANG_POLISH:
        return language::polish;
    case LANG_TURKISH:
        return language::turkish;
    case LANG_DUTCH:
        return language::dutch;
    case LANG_HINDI:
        return language::hindi;
    case LANG_BENGALI:
        return language::bengali;
    case LANG_ARABIC:
        return language::arabic;
    case LANG_URDU:
        return language::urdu;
    case LANG_INDONESIAN:
        return language::indonesian;
    case LANG_VIETNAMESE:
        return language::vietnamese;
    case LANG_MARATHI:
        return language::marathi;
    case LANG_TELUGU:
        return language::telugu;
    case LANG_TAMIL:
        return language::tamil;
    case LANG_GUJARATI:
        return language::gujarati;
    case LANG_PUNJABI:
        return language::punjabi;
    case LANG_PERSIAN:
        return language::persian;
    case LANG_PASHTO:
        return language::pashto;
    case LANG_HAUSA:
        return language::hausa;
    case LANG_SWAHILI:
        return language::swahili;
    case LANG_THAI:
        return language::thai;
    case LANG_MALAY:
        return language::malay;
    case LANG_FILIPINO:
        return language::filipino;
    default:
        return language::english;
    }
}

const elevated_notification_text &localized_elevated_notification() noexcept
{
    return elevated_texts[static_cast<std::size_t>(current_language())];
}

const no_terminal_notification_text &localized_no_terminal_notification() noexcept
{
    return no_terminal_texts[static_cast<std::size_t>(current_language())];
}

const launch_failure_notification_text &localized_launch_failure_notification() noexcept
{
    return launch_failure_texts[static_cast<std::size_t>(current_language())];
}

const not_packaged_notification_text &localized_not_packaged_notification() noexcept
{
    return not_packaged_texts[static_cast<std::size_t>(current_language())];
}

win32::u16cstring_view localized_open_report() noexcept
{
    return open_report_texts[static_cast<std::size_t>(current_language())];
}

win32::u16cstring_view localized_install_terminal() noexcept
{
    return install_terminal_texts[static_cast<std::size_t>(current_language())];
}

} // namespace notification
