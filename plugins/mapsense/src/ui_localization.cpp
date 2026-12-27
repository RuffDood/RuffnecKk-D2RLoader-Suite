#include "ui_localization.hpp"

#include <D2RLPlugin/api.h>
#include <RuffnecKk/localization.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace RuffnecKk::MapSense {
namespace {

using Translation = std::array<const char*, UiLanguageCount>;

struct LanguageFingerprint final {
    std::string_view text;
    UiLanguage language;
};

constexpr std::array LanguageFingerprints{
    LanguageFingerprint{"Defense: %d", UiLanguage::English},
    LanguageFingerprint{"防禦：%d", UiLanguage::TraditionalChinese},
    LanguageFingerprint{"Verteidigung: %d", UiLanguage::German},
    LanguageFingerprint{"Defensa: %d", UiLanguage::Spanish},
    LanguageFingerprint{"Défense : %d", UiLanguage::French},
    LanguageFingerprint{"Difesa: %d", UiLanguage::Italian},
    LanguageFingerprint{"방어력: %d", UiLanguage::Korean},
    LanguageFingerprint{"Obrona: %d", UiLanguage::Polish},
    LanguageFingerprint{"防御力: %d", UiLanguage::Japanese},
    LanguageFingerprint{"Defesa: %d", UiLanguage::BrazilianPortuguese},
    LanguageFingerprint{"Защита: %d", UiLanguage::Russian},
    LanguageFingerprint{"防御: %d", UiLanguage::SimplifiedChinese},
};

// Column order follows UiLanguage. These strings belong to MapSense and are
// therefore embedded in the plugin; D2R remains authoritative for all game
// content names. Spanish wording is deliberately neutral for esES and esMX.
constexpr std::array<Translation, UiTextCount> TextCatalog{{
    {{"Open", "開啟", "Öffnen", "Abrir", "Ouvrir", "Apri", "열기", "Otwórz", "開く", "Abrir", "Открыть", "打开"}},
    {{"Open (OFF)", "開啟（關閉）", "Öffnen (AUS)", "Abrir (DESACTIVADO)", "Ouvrir (DÉSACTIVÉ)", "Apri (DISATTIVATO)", "열기 (꺼짐)", "Otwórz (WYŁ.)", "開く（オフ）", "Abrir (DESATIVADO)", "Открыть (ВЫКЛ.)", "打开（关闭）"}},
    {{"Collapse", "收合", "Einklappen", "Contraer", "Réduire", "Comprimi", "접기", "Zwiń", "折りたたむ", "Recolher", "Свернуть", "收起"}},
    {{"Enable MapSense", "啟用 MapSense", "MapSense aktivieren", "Activar MapSense", "Activer MapSense", "Attiva MapSense", "MapSense 활성화", "Włącz MapSense", "MapSenseを有効化", "Ativar MapSense", "Включить MapSense", "启用 MapSense"}},
    {{"Menu Appearance and Size", "選單外觀與大小", "Menü: Darstellung und Größe", "Apariencia y tamaño del menú", "Apparence et taille du menu", "Aspetto e dimensioni del menu", "메뉴 모양 및 크기", "Wygląd i rozmiar menu", "メニューの外観とサイズ", "Aparência e tamanho do menu", "Внешний вид и размер меню", "菜单外观与大小"}},
    {{"Menu Theme", "選單主題", "Menüdesign", "Tema del menú", "Thème du menu", "Tema del menu", "메뉴 테마", "Motyw menu", "メニューテーマ", "Tema do menu", "Тема меню", "菜单主题"}},
    {{"Interface Scale", "介面縮放", "Oberflächenskalierung", "Escala de la interfaz", "Échelle de l’interface", "Scala dell’interfaccia", "인터페이스 크기", "Skala interfejsu", "インターフェース倍率", "Escala da interface", "Масштаб интерфейса", "界面缩放"}},
    {{"Automatic", "自動", "Automatisch", "Automático", "Automatique", "Automatico", "자동", "Automatycznie", "自動", "Automático", "Автоматически", "自动"}},
    {{"Map & Reveal", "地圖與揭示", "Karte & Aufdecken", "Mapa y revelado", "Carte et révélation", "Mappa e rivelazione", "지도 및 공개", "Mapa i odkrywanie", "マップと表示", "Mapa e revelação", "Карта и открытие", "地图与揭示"}},
    {{"Reveal Map", "揭示地圖", "Karte aufdecken", "Revelar mapa", "Révéler la carte", "Rivela mappa", "지도 공개", "Odkryj mapę", "マップを表示", "Revelar mapa", "Открыть карту", "揭示地图"}},
    {{"Reveal only map labels", "僅顯示地圖標籤", "Nur Kartenbeschriftungen aufdecken", "Revelar solo las etiquetas del mapa", "Révéler uniquement les libellés de la carte", "Rivela solo le etichette della mappa", "지도 이름표만 공개", "Odkryj tylko etykiety mapy", "マップのラベルのみ表示", "Revelar apenas os rótulos do mapa", "Показать только подписи карты", "仅显示地图标签"}},
    {{"Additions Opacity", "附加標記透明度", "Deckkraft der Ergänzungen", "Opacidad de elementos añadidos", "Opacité des ajouts", "Opacità degli elementi aggiunti", "추가 요소 불투명도", "Krycie dodatków", "追加表示の不透明度", "Opacidade dos elementos adicionais", "Прозрачность дополнений", "附加标记不透明度"}},
    {{"Monsters", "怪物", "Monster", "Monstruos", "Monstres", "Mostri", "괴물", "Potwory", "モンスター", "Monstros", "Монстры", "怪物"}},
    {{"Show Monsters", "顯示怪物", "Monster anzeigen", "Mostrar monstruos", "Afficher les monstres", "Mostra mostri", "괴물 표시", "Pokaż potwory", "モンスターを表示", "Mostrar monstros", "Показывать монстров", "显示怪物"}},
    {{"Normal", "普通", "Normal", "Normal", "Normal", "Normale", "일반", "Zwykły", "通常", "Normal", "Обычный", "普通"}},
    {{"Minion", "隨從", "Diener", "Esbirro", "Serviteur", "Servitore", "하수인", "Sługa", "ミニオン", "Lacaio", "Миньон", "仆从"}},
    {{"Champion", "勇士", "Champion", "Campeón", "Champion", "Campione", "용사", "Czempion", "チャンピオン", "Campeão", "Чемпион", "勇士"}},
    {{"Unique", "獨特", "Einzigartig", "Único", "Unique", "Unico", "고유", "Unikalny", "ユニーク", "Único", "Уникальный", "独特"}},
    {{"Super Unique / Boss", "超級獨特／首領", "Superunikat / Boss", "Súper único / Jefe", "Super unique / Boss", "Super unico / Boss", "슈퍼 유니크 / 우두머리", "Superunikat / Boss", "スーパーユニーク / ボス", "Superúnico / Chefe", "Суперуникальный / Босс", "超级独特／首领"}},
    {{"Immunities", "免疫", "Immunitäten", "Inmunidades", "Immunités", "Immunità", "면역", "Odporności", "無効属性", "Imunidades", "Иммунитеты", "免疫"}},
    {{"Show Immunities", "顯示免疫", "Immunitäten anzeigen", "Mostrar inmunidades", "Afficher les immunités", "Mostra immunità", "면역 표시", "Pokaż odporności", "無効属性を表示", "Mostrar imunidades", "Показывать иммунитеты", "显示免疫"}},
    {{"Indicator Size", "指示器大小", "Indikatorgröße", "Tamaño del indicador", "Taille de l’indicateur", "Dimensione indicatore", "표시기 크기", "Rozmiar wskaźnika", "インジケーターサイズ", "Tamanho do indicador", "Размер индикатора", "指示器大小"}},
    {{"Halo Thickness", "光環粗細", "Halo-Stärke", "Grosor del halo", "Épaisseur du halo", "Spessore alone", "후광 두께", "Grubość obwódki", "ハローの太さ", "Espessura do halo", "Толщина ореола", "光环粗细"}},
    {{"Colors", "顏色", "Farben", "Colores", "Couleurs", "Colori", "색상", "Kolory", "色", "Cores", "Цвета", "颜色"}},
    {{"Missiles", "投射物", "Projektile", "Proyectiles", "Projectiles", "Proiettili", "투사체", "Pociski", "飛翔物", "Projéteis", "Снаряды", "投射物"}},
    {{"Show Missiles", "顯示投射物", "Projektile anzeigen", "Mostrar proyectiles", "Afficher les projectiles", "Mostra proiettili", "투사체 표시", "Pokaż pociski", "飛翔物を表示", "Mostrar projéteis", "Показывать снаряды", "显示投射物"}},
    {{"Fire", "火焰", "Feuer", "Fuego", "Feu", "Fuoco", "화염", "Ogień", "火炎", "Fogo", "Огонь", "火焰"}},
    {{"Cold", "冰寒", "Kälte", "Frío", "Froid", "Freddo", "냉기", "Zimno", "冷気", "Gelo", "Холод", "冰寒"}},
    {{"Cold / Ice", "冰寒／冰霜", "Kälte / Eis", "Frío / Hielo", "Froid / Glace", "Freddo / Ghiaccio", "냉기 / 얼음", "Zimno / Lód", "冷気 / 氷", "Gelo / Gelo intenso", "Холод / Лёд", "冰寒／冰霜"}},
    {{"Lightning", "閃電", "Blitz", "Rayo", "Foudre", "Fulmine", "번개", "Błyskawice", "稲妻", "Raio", "Молния", "闪电"}},
    {{"Poison", "毒素", "Gift", "Veneno", "Poison", "Veleno", "독", "Trucizna", "毒", "Veneno", "Яд", "毒素"}},
    {{"Physical", "物理", "Physisch", "Físico", "Physique", "Fisico", "물리", "Fizyczne", "物理", "Físico", "Физический", "物理"}},
    {{"Magic", "魔法", "Magie", "Magia", "Magie", "Magia", "마법", "Magia", "魔法", "Magia", "Магия", "魔法"}},
    {{"Objects", "物件", "Objekte", "Objetos", "Objets", "Oggetti", "오브젝트", "Obiekty", "オブジェクト", "Objetos", "Объекты", "物件"}},
    {{"Show Automap Objects", "顯示自動地圖物件", "Automap-Objekte anzeigen", "Mostrar objetos del mapa automático", "Afficher les objets de l’automappe", "Mostra oggetti della mappa automatica", "자동 지도 오브젝트 표시", "Pokaż obiekty automapy", "オートマップのオブジェクトを表示", "Mostrar objetos do mapa automático", "Показывать объекты автокарты", "显示自动地图物件"}},
    {{"Exit Labels", "出口標籤", "Ausgangsbeschriftungen", "Etiquetas de salidas", "Étiquettes des sorties", "Etichette uscite", "출구 이름", "Etykiety wyjść", "出口ラベル", "Rótulos de saídas", "Подписи выходов", "出口标签"}},
    {{"Show Exit Labels", "顯示出口標籤", "Ausgangsbeschriftungen anzeigen", "Mostrar etiquetas de salidas", "Afficher les étiquettes des sorties", "Mostra etichette uscite", "출구 이름 표시", "Pokaż etykiety wyjść", "出口ラベルを表示", "Mostrar rótulos de saídas", "Показывать подписи выходов", "显示出口标签"}},
    {{"Waypoint Labels", "傳送站標籤", "Wegpunktbeschriftungen", "Etiquetas de transportadores", "Étiquettes des relais", "Etichette crocevia", "순간이동진 이름", "Etykiety punktów nawigacyjnych", "ウェイポイントラベル", "Rótulos de pontos de senda", "Подписи точек перехода", "传送点标签"}},
    {{"Show Waypoint Labels", "顯示傳送站標籤", "Wegpunktbeschriftungen anzeigen", "Mostrar etiquetas de transportadores", "Afficher les étiquettes des relais", "Mostra etichette crocevia", "순간이동진 이름 표시", "Pokaż etykiety punktów nawigacyjnych", "ウェイポイントラベルを表示", "Mostrar rótulos de pontos de senda", "Показывать подписи точек перехода", "显示传送点标签"}},
    {{"Shrine Labels", "神殿標籤", "Schreinbeschriftungen", "Etiquetas de santuarios", "Étiquettes des sanctuaires", "Etichette santuari", "성소 이름", "Etykiety kapliczek", "祠ラベル", "Rótulos de santuários", "Подписи святилищ", "神殿标签"}},
    {{"Show Shrine Labels", "顯示神殿標籤", "Schreinbeschriftungen anzeigen", "Mostrar etiquetas de santuarios", "Afficher les étiquettes des sanctuaires", "Mostra etichette santuari", "성소 이름 표시", "Pokaż etykiety kapliczek", "祠ラベルを表示", "Mostrar rótulos de santuários", "Показывать подписи святилищ", "显示神殿标签"}},
    {{"Chests", "寶箱", "Truhen", "Cofres", "Coffres", "Forzieri", "상자", "Skrzynie", "宝箱", "Baús", "Сундуки", "宝箱"}},
    {{"Show Chests", "顯示寶箱", "Truhen anzeigen", "Mostrar cofres", "Afficher les coffres", "Mostra forzieri", "상자 표시", "Pokaż skrzynie", "宝箱を表示", "Mostrar baús", "Показывать сундуки", "显示宝箱"}},
    {{"Marker Size", "標記大小", "Markierungsgröße", "Tamaño del marcador", "Taille du marqueur", "Dimensione indicatore", "표식 크기", "Rozmiar znacznika", "マーカーサイズ", "Tamanho do marcador", "Размер маркера", "标记大小"}},
    {{"Locked Lock Color", "上鎖標記顏色", "Farbe für verschlossene Schlösser", "Color de cierre bloqueado", "Couleur du verrou fermé", "Colore serratura chiusa", "잠긴 자물쇠 색상", "Kolor zamkniętego zamka", "施錠マークの色", "Cor da trava fechada", "Цвет закрытого замка", "上锁标记颜色"}},
    {{"Trapped Lock Color", "陷阱標記顏色", "Farbe für Fallen-Schlösser", "Color de cierre con trampa", "Couleur du verrou piégé", "Colore serratura con trappola", "함정 자물쇠 색상", "Kolor zamka z pułapką", "罠マークの色", "Cor da trava com armadilha", "Цвет замка с ловушкой", "陷阱标记颜色"}},
    {{"Special Chests", "特殊寶箱", "Besondere Truhen", "Cofres especiales", "Coffres spéciaux", "Forzieri speciali", "특수 상자", "Specjalne skrzynie", "特殊な宝箱", "Baús especiais", "Особые сундуки", "特殊宝箱"}},
    {{"Show Special Chests", "顯示特殊寶箱", "Besondere Truhen anzeigen", "Mostrar cofres especiales", "Afficher les coffres spéciaux", "Mostra forzieri speciali", "특수 상자 표시", "Pokaż specjalne skrzynie", "特殊な宝箱を表示", "Mostrar baús especiais", "Показывать особые сундуки", "显示特殊宝箱"}},
    {{"Armor Racks", "護甲架", "Rüstungsständer", "Expositores de armaduras", "Râteliers d’armures", "Rastrelliere per armature", "방어구 거치대", "Stojaki na zbroje", "防具ラック", "Suportes de armadura", "Стойки для доспехов", "护甲架"}},
    {{"Show Armor Racks", "顯示護甲架", "Rüstungsständer anzeigen", "Mostrar expositores de armaduras", "Afficher les râteliers d’armures", "Mostra rastrelliere per armature", "방어구 거치대 표시", "Pokaż stojaki na zbroje", "防具ラックを表示", "Mostrar suportes de armadura", "Показывать стойки для доспехов", "显示护甲架"}},
    {{"Weapon Racks", "武器架", "Waffenständer", "Expositores de armas", "Râteliers d’armes", "Rastrelliere per armi", "무기 거치대", "Stojaki na broń", "武器ラック", "Suportes de armas", "Стойки для оружия", "武器架"}},
    {{"Show Weapon Racks", "顯示武器架", "Waffenständer anzeigen", "Mostrar expositores de armas", "Afficher les râteliers d’armes", "Mostra rastrelliere per armi", "무기 거치대 표시", "Pokaż stojaki na broń", "武器ラックを表示", "Mostrar suportes de armas", "Показывать стойки для оружия", "显示武器架"}},
    {{"Navigation", "導航", "Navigation", "Navegación", "Navigation", "Navigazione", "길찾기", "Nawigacja", "ナビゲーション", "Navegação", "Навигация", "导航"}},
    {{"Line Thickness", "線條粗細", "Linienstärke", "Grosor de línea", "Épaisseur de ligne", "Spessore linea", "선 두께", "Grubość linii", "線の太さ", "Espessura da linha", "Толщина линии", "线条粗细"}},
    {{"Waypoint", "傳送站", "Wegpunkt", "Transportador", "Relais", "Crocevia", "순간이동진", "Punkt nawigacyjny", "ウェイポイント", "Ponto de senda", "Точка перехода", "传送点"}},
    {{"Waypoint Line", "傳送站路線", "Wegpunktlinie", "Línea al transportador", "Ligne vers le relais", "Linea crocevia", "순간이동진 경로", "Linia do punktu nawigacyjnego", "ウェイポイント線", "Linha do ponto de senda", "Линия к точке перехода", "传送点路线"}},
    {{"Main Progression", "主要進度", "Hauptfortschritt", "Progresión principal", "Progression principale", "Progressione principale", "주요 진행", "Główny postęp", "メイン進行", "Progressão principal", "Основной путь", "主要进度"}},
    {{"Main Progression Line", "主要進度路線", "Hauptfortschrittslinie", "Línea de progresión principal", "Ligne de progression principale", "Linea progressione principale", "주요 진행 경로", "Linia głównego postępu", "メイン進行線", "Linha de progressão principal", "Линия основного пути", "主要进度路线"}},
    {{"Quest Targets", "任務目標", "Questziele", "Objetivos de misión", "Objectifs de quête", "Obiettivi missione", "퀘스트 목표", "Cele zadań", "クエスト目標", "Alvos de missão", "Цели заданий", "任务目标"}},
    {{"Quest Target Line", "任務目標路線", "Questziellinie", "Línea al objetivo de misión", "Ligne vers l’objectif de quête", "Linea obiettivo missione", "퀘스트 목표 경로", "Linia celu zadania", "クエスト目標線", "Linha ao alvo de missão", "Линия к цели задания", "任务目标路线"}},
    {{"Custom Levels", "自訂區域", "Eigene Gebiete", "Zonas personalizadas", "Zones personnalisées", "Aree personalizzate", "사용자 지정 지역", "Niestandardowe obszary", "カスタムエリア", "Áreas personalizadas", "Пользовательские области", "自定义区域"}},
    {{"Custom Level Lines", "自訂區域路線", "Linien zu eigenen Gebieten", "Líneas a zonas personalizadas", "Lignes vers les zones personnalisées", "Linee aree personalizzate", "사용자 지정 지역 경로", "Linie do niestandardowych obszarów", "カスタムエリア線", "Linhas para áreas personalizadas", "Линии к пользовательским областям", "自定义区域路线"}},
    {{"(to add more custom destinations, configure in TOML)", "（若要新增更多自訂目的地，請在 TOML 中設定）", "(weitere eigene Ziele in TOML konfigurieren)", "(para añadir más destinos personalizados, configúralos en TOML)", "(pour ajouter d’autres destinations personnalisées, configurez-les dans le TOML)", "(per aggiungere altre destinazioni personalizzate, configurale nel TOML)", "(사용자 지정 목적지를 더 추가하려면 TOML에서 설정하세요)", "(aby dodać więcej własnych celów, skonfiguruj je w TOML)", "（カスタム目的地を追加するにはTOMLで設定してください）", "(para adicionar mais destinos personalizados, configure-os no TOML)", "(чтобы добавить другие пользовательские цели, настройте их в TOML)", "（若要添加更多自定义目的地，请在 TOML 中设置）"}},
    {{"Line Color", "線條顏色", "Linienfarbe", "Color de línea", "Couleur de ligne", "Colore linea", "선 색상", "Kolor linii", "線の色", "Cor da linha", "Цвет линии", "线条颜色"}},
    {{"Direct Line", "直接路線", "Direkte Linie", "Línea directa", "Ligne directe", "Linea diretta", "직접 선", "Linia bezpośrednia", "直接ライン", "Linha direta", "Прямая линия", "直线路线"}},
    {{"Run/Walk GPS Line", "GPS 跑步/步行路線", "GPS-Linie zum Laufen/Gehen", "Línea GPS para correr/caminar", "Ligne GPS course/marche", "Linea GPS corsa/cammino", "달리기/걷기 GPS 선", "Linia GPS biegu/chodu", "走る/歩く GPS ライン", "Linha GPS para correr/caminhar", "GPS-линия бега/ходьбы", "跑步/步行 GPS 路线"}},
    {{"Teleport GPS Line", "GPS 傳送路線", "GPS-Teleportlinie", "Línea GPS de teletransporte", "Ligne GPS de téléportation", "Linea GPS di teletrasporto", "순간이동 GPS 선", "Linia GPS teleportacji", "テレポート GPS ライン", "Linha GPS de teleporte", "GPS-линия телепортации", "传送 GPS 路线"}},
    {{"GPS helper unavailable", "GPS 協助程式不可用", "GPS-Helfer nicht verfügbar", "Asistente GPS no disponible", "Assistant GPS indisponible", "Assistente GPS non disponibile", "GPS 도우미를 사용할 수 없음", "Pomocnik GPS niedostępny", "GPS ヘルパーは利用できません", "Auxiliar GPS indisponível", "Помощник GPS недоступен", "GPS 助手不可用"}},
    {{"Waiting for destination", "等待目的地", "Warte auf Ziel", "Esperando destino", "En attente d’une destination", "In attesa della destinazione", "목적지 대기 중", "Oczekiwanie na cel", "目的地を待機中", "Aguardando destino", "Ожидание пункта назначения", "等待目的地"}},
    {{"Calculating route", "計算路線中", "Route wird berechnet", "Calculando ruta", "Calcul de l’itinéraire", "Calcolo del percorso", "경로 계산 중", "Obliczanie trasy", "ルートを計算中", "Calculando rota", "Расчёт маршрута", "正在计算路线"}},
    {{"No route", "無路線", "Keine Route", "Sin ruta", "Aucun itinéraire", "Nessun percorso", "경로 없음", "Brak trasy", "ルートなし", "Sem rota", "Нет маршрута", "无路线"}},
    {{"Route ready", "路線就緒", "Route bereit", "Ruta lista", "Itinéraire prêt", "Percorso pronto", "경로 준비됨", "Trasa gotowa", "ルート準備完了", "Rota pronta", "Маршрут готов", "路线就绪"}},
    {{"Shape", "形狀", "Form", "Forma", "Forme", "Forma", "모양", "Kształt", "形状", "Forma", "Форма", "形状"}},
    {{"Player Cross", "玩家十字", "Spielerkreuz", "Cruz de jugador", "Croix de joueur", "Croce giocatore", "플레이어 십자", "Krzyż gracza", "プレイヤークロス", "Cruz de jogador", "Крест игрока", "玩家十字"}},
    {{"Dot", "圓點", "Punkt", "Punto", "Point", "Punto", "점", "Kropka", "点", "Ponto", "Точка", "圆点"}},
    {{"Style", "樣式", "Stil", "Estilo", "Style", "Stile", "스타일", "Styl", "スタイル", "Estilo", "Стиль", "样式"}},
    {{"Colored i", "彩色 i", "Farbiges i", "i coloreada", "i coloré", "i colorata", "색상 i", "Kolorowe i", "色付き i", "i colorido", "Цветная i", "彩色 i"}},
    {{"Split Halo", "分段光環", "Geteilter Halo", "Halo dividido", "Halo divisé", "Alone diviso", "분할 후광", "Podzielona obwódka", "分割ハロー", "Halo dividido", "Разделённый ореол", "分段光环"}},
    {{"Color", "顏色", "Farbe", "Color", "Couleur", "Colore", "색상", "Kolor", "色", "Cor", "Цвет", "颜色"}},
    {{"Size", "大小", "Größe", "Tamaño", "Taille", "Dimensione", "크기", "Rozmiar", "サイズ", "Tamanho", "Размер", "大小"}},
    {{"Thickness", "粗細", "Stärke", "Grosor", "Épaisseur", "Spessore", "두께", "Grubość", "太さ", "Espessura", "Толщина", "粗细"}},
    {{"Names", "名稱", "Namen", "Nombres", "Noms", "Nomi", "이름", "Nazwy", "名前", "Nomes", "Имена", "名称"}},
    {{"Show Names", "顯示名稱", "Namen anzeigen", "Mostrar nombres", "Afficher les noms", "Mostra nomi", "이름 표시", "Pokaż nazwy", "名前を表示", "Mostrar nomes", "Показывать имена", "显示名称"}},
    {{"Name Size", "名稱大小", "Namensgröße", "Tamaño del nombre", "Taille du nom", "Dimensione nome", "이름 크기", "Rozmiar nazwy", "名前のサイズ", "Tamanho do nome", "Размер имени", "名称大小"}},
    {{"Name Color", "名稱顏色", "Namensfarbe", "Color del nombre", "Couleur du nom", "Colore nome", "이름 색상", "Kolor nazwy", "名前の色", "Cor do nome", "Цвет имени", "名称颜色"}},
    {{"Text Size", "文字大小", "Textgröße", "Tamaño del texto", "Taille du texte", "Dimensione testo", "텍스트 크기", "Rozmiar tekstu", "テキストサイズ", "Tamanho do texto", "Размер текста", "文字大小"}},
    {{"Text Color", "文字顏色", "Textfarbe", "Color del texto", "Couleur du texte", "Colore testo", "텍스트 색상", "Kolor tekstu", "テキストの色", "Cor do texto", "Цвет текста", "文字颜色"}},
    {{"Marker Color", "標記顏色", "Markierungsfarbe", "Color del marcador", "Couleur du marqueur", "Colore indicatore", "표식 색상", "Kolor znacznika", "マーカーの色", "Cor do marcador", "Цвет маркера", "标记颜色"}},
    {{"Sanctuary Gold", "聖休亞瑞之金", "Sanktuario-Gold", "Oro de Santuario", "Or de Sanctuaire", "Oro di Sanctuarium", "성역의 황금", "Złoto Sanktuarium", "サンクチュアリ・ゴールド", "Ouro de Santuário", "Золото Санктуария", "庇护之地金色"}},
    {{"Hellfire", "地獄火", "Höllenfeuer", "Fuego infernal", "Feu infernal", "Fuoco infernale", "지옥불", "Ogień piekielny", "業火", "Fogo infernal", "Адское пламя", "地狱火"}},
    {{"Horadric Sand", "赫拉迪姆之沙", "Horadrischer Sand", "Arena horádrica", "Sable horadrique", "Sabbia horadrica", "호라드림의 모래", "Horadrimski piasek", "ホラドリムの砂", "Areia horádrica", "Хорадрический песок", "赫拉迪姆之沙"}},
    {{"Arcane Sanctuary", "秘法聖殿", "Geheime Zuflucht", "Santuario Arcano", "Sanctuaire des Arcanes", "Santuario Arcano", "비전의 성역", "Tajemne Sanktuarium", "深遠なる聖域", "Santuário Arcano", "Магическое убежище", "神秘避难所"}},
    {{"Tristram Moon", "崔斯特姆之月", "Tristram-Mond", "Luna de Tristram", "Lune de Tristram", "Luna di Tristram", "트리스트럼의 달", "Księżyc Tristram", "トリストラムの月", "Lua de Tristram", "Луна Тристрама", "崔斯特姆之月"}},
    {{"Kurast Jade", "庫拉斯特翡翠", "Kurast-Jade", "Jade de Kurast", "Jade de Kurast", "Giada di Kurast", "쿠라스트 비취", "Jadeit Kurast", "クラストの翡翠", "Jade de Kurast", "Нефрит Кураста", "库拉斯特翡翠"}},
    {{"Necromancer Bone", "死靈法師之骨", "Totenbeschwörerknochen", "Hueso de nigromante", "Os de nécromancien", "Osso del negromante", "강령술사의 뼈", "Kość nekromanty", "ネクロマンサーの骨", "Osso de necromante", "Кость некроманта", "死灵法师之骨"}},
    {{"Harrogath Frost", "哈洛加斯冰霜", "Harrogath-Frost", "Escarcha de Harrogath", "Givre d’Harrogath", "Gelo di Harrogath", "하로가스의 서리", "Szron Harrogath", "ハロガスの霜", "Geada de Harrogath", "Мороз Харрогата", "哈洛加斯冰霜"}},
    {{"Blood Moor", "鮮血荒地", "Blutmoor", "Páramo Sangriento", "Lande sanglante", "Brughiera Insanguinata", "핏빛 황무지", "Krwawe Wrzosowisko", "血の荒野", "Charneca Sangrenta", "Кровавое болото", "鲜血荒地"}},
    {{"High Contrast", "高對比", "Hoher Kontrast", "Alto contraste", "Contraste élevé", "Contrasto elevato", "고대비", "Wysoki kontrast", "ハイコントラスト", "Alto contraste", "Высокая контрастность", "高对比"}},
    {{"Adapt routes to mod shortcuts", "依模組捷徑調整路線", "Routen an Mod-Abkürzungen anpassen", "Adaptar rutas a atajos del mod", "Adapter les itinéraires aux raccourcis du mod", "Adatta i percorsi alle scorciatoie della mod", "모드 지름길에 맞게 경로 조정", "Dostosuj trasy do skrótów moda", "MODの近道にルートを合わせる", "Adaptar rotas aos atalhos do mod", "Учитывать сокращённые пути мода", "根据模组捷径调整路线"}},
    {{"Show shortcut routes in towns", "在城鎮顯示捷徑路線", "Abkürzungsrouten in Städten anzeigen", "Mostrar rutas de atajos en ciudades", "Afficher les raccourcis en ville", "Mostra le scorciatoie in città", "마을에서 지름길 경로 표시", "Pokaż skróty w miastach", "町で近道ルートを表示", "Mostrar atalhos nas cidades", "Показывать сокращённые пути в городах", "在城镇显示捷径路线"}},
    {{"Drop Markers", "掉落標記", "Drop-Markierungen", "Marcadores de botín", "Marqueurs de butin", "Indicatori di bottino", "드롭 표시", "Znaczniki łupów", "ドロップマーカー", "Marcadores de saque", "Метки добычи", "掉落标记"}},
    {{"Rune", "符文", "Rune", "Runa", "Rune", "Runa", "룬", "Runa", "ルーン", "Runa", "Руна", "符文"}},
    {{"Chat line", "聊天訊息", "Chatzeile", "Línea de chat", "Ligne de discussion", "Riga in chat", "채팅 메시지", "Wiersz czatu", "チャット表示", "Linha no chat", "Строка в чате", "聊天消息"}},
    {{"Pop-up Text", "彈出文字", "Einblendungstext", "Texto emergente", "Texte à l’écran", "Testo a schermo", "팝업 텍스트", "Tekst powiadomienia", "ポップアップテキスト", "Texto na tela", "Всплывающий текст", "弹出文字"}},
    {{"No runes were read from the active game tables.", "未從目前的遊戲資料表讀取到任何符文。", "Aus den aktiven Spieltabellen wurden keine Runen gelesen.", "No se leyó ninguna runa de las tablas de juego activas.", "Aucune rune n’a été lue dans les tables de jeu actives.", "Nessuna runa letta dalle tabelle di gioco attive.", "활성 게임 테이블에서 룬을 읽지 못했습니다.", "Nie odczytano żadnych run z aktywnych tabel gry.", "有効なゲームテーブルからルーンを読み込めませんでした。", "Nenhuma runa foi lida das tabelas de jogo ativas.", "Руны не прочитаны из активных игровых таблиц.", "未从当前的游戏数据表读取到任何符文。"}},
    {{"{item} dropped", "{item} 已掉落", "Gefallen: {item}", "Ha caído: {item}", "Tombé : {item}", "Caduto: {item}", "{item} 드롭됨", "Wypadło: {item}", "{item}がドロップしました", "Caiu: {item}", "Выпало: {item}", "{item} 已掉落"}},
    {{"Light Beams", "光束", "Lichtstrahlen", "Haces de luz", "Faisceaux lumineux", "Fasci di luce", "광선", "Snopy światła", "光の柱", "Feixes de luz", "Световые лучи", "光束"}},
    {{"The game's own light beam on the item while it lies on the ground.", "物品在地上時，顯示遊戲本身的光束。", "Der spieleigene Lichtstrahl über dem Gegenstand, solange er am Boden liegt.", "El haz de luz del propio juego sobre el objeto mientras está en el suelo.", "Le faisceau lumineux du jeu lui-même sur l’objet tant qu’il est au sol.", "Il fascio di luce del gioco stesso sull’oggetto finché è a terra.", "아이템이 바닥에 있는 동안 게임 자체의 광선을 표시합니다.", "Własny snop światła gry nad przedmiotem, dopóki leży na ziemi.", "アイテムが地面にある間、ゲーム本来の光の柱を表示します。", "O feixe de luz do próprio jogo sobre o item enquanto ele está no chão.", "Собственный световой луч игры над предметом, пока он лежит на земле.", "物品在地上时，显示游戏自身的光束。"}},
    {{"Light Beams are off: the game's add-overlay routine was not found or failed verification.", "光束已關閉：找不到遊戲的覆蓋層新增函式，或其驗證失敗。", "Lichtstrahlen aus: Die Overlay-Routine des Spiels wurde nicht gefunden oder nicht bestätigt.", "Haces de luz desactivados: no se encontró la rutina de superposición del juego o falló su verificación.", "Faisceaux lumineux désactivés : la routine d’ajout de superposition du jeu est introuvable ou n’a pas été vérifiée.", "Fasci di luce disattivati: la routine di sovrapposizione del gioco non è stata trovata o non ha superato la verifica.", "광선 꺼짐: 게임의 오버레이 추가 루틴을 찾지 못했거나 검증에 실패했습니다.", "Snopy światła wyłączone: nie znaleziono procedury nakładki gry lub nie przeszła weryfikacji.", "光の柱はオフ：ゲームのオーバーレイ追加ルーチンが見つからないか、検証に失敗しました。", "Feixes de luz desativados: a rotina de sobreposição do jogo não foi encontrada ou falhou na verificação.", "Световые лучи выключены: процедура наложения игры не найдена или не прошла проверку.", "光束已关闭：找不到游戏的覆盖层添加函数，或其验证失败。"}},
    {{"Light Beams are off in legacy graphics: the beam is HD art. Chat lines and pop-up text keep working.", "傳統畫面下光束關閉：光束是高畫質美術。聊天訊息與彈出文字照常運作。", "Lichtstrahlen im Legacy-Grafikmodus aus: Sie sind HD-Grafik. Chatzeilen und Einblendungstexte funktionieren weiter.", "Haces de luz desactivados con gráficos clásicos: son arte HD. Las líneas de chat y el texto emergente siguen funcionando.", "Faisceaux lumineux désactivés en graphismes d’origine : c’est un élément HD. Les lignes de discussion et le texte à l’écran restent actifs.", "Fasci di luce disattivati con la grafica classica: sono grafica HD. Righe in chat e testo a schermo continuano a funzionare.", "레거시 그래픽에서는 광선이 꺼집니다. HD 그래픽 요소이기 때문입니다. 채팅 메시지와 팝업 텍스트는 계속 작동합니다.", "Snopy światła wyłączone w klasycznej grafice: to grafika HD. Wiersze czatu i tekst powiadomień nadal działają.", "レガシーグラフィックでは光の柱はオフ：HDグラフィックのためです。チャット表示とポップアップテキストは引き続き動作します。", "Feixes de luz desativados nos gráficos clássicos: são arte HD. Linhas no chat e texto na tela continuam funcionando.", "Световые лучи выключены в классической графике: это HD-графика. Строки в чате и всплывающий текст работают.", "传统画面下光束关闭：光束是高清美术。聊天消息与弹出文字照常运作。"}},
    {{"Item", "物品", "Gegenstand", "Objeto", "Objet", "Oggetto", "아이템", "Przedmiot", "アイテム", "Item", "Предмет", "物品"}},
    {{"Search by name, base, set or kind", "依名稱、底材、套裝或種類搜尋", "Nach Name, Basis, Set oder Art suchen", "Buscar por nombre, base, conjunto o tipo", "Rechercher par nom, base, panoplie ou type", "Cerca per nome, base, set o tipo", "이름, 기본 아이템, 세트, 종류로 검색", "Szukaj wg nazwy, bazy, zestawu lub rodzaju", "名前・ベース・セット・種類で検索", "Buscar por nome, base, conjunto ou tipo", "Поиск по названию, основе, комплекту или типу", "按名称、底材、套装或种类搜索"}},
    {{"All", "全部", "Alle", "Todo", "Tout", "Tutti", "전체", "Wszystko", "すべて", "Tudo", "Все", "全部"}},
    {{"Unique {base}", "暗金 {base}", "Einzigartig: {base}", "{base} único", "{base} unique", "{base} unico", "유니크 {base}", "Unikat: {base}", "ユニーク {base}", "{base} único", "Уникальный предмет: {base}", "暗金 {base}"}},
    {{"Set {base}", "套裝 {base}", "Set: {base}", "{base} de conjunto", "{base} de panoplie", "{base} del set", "세트 {base}", "Zestaw: {base}", "セット {base}", "{base} de conjunto", "Комплект: {base}", "套装 {base}"}},
    {{"No items match the search.", "沒有符合搜尋的物品。", "Kein Gegenstand entspricht der Suche.", "Ningún objeto coincide con la búsqueda.", "Aucun objet ne correspond à la recherche.", "Nessun oggetto corrisponde alla ricerca.", "검색과 일치하는 아이템이 없습니다.", "Żaden przedmiot nie pasuje do wyszukiwania.", "検索に一致するアイテムはありません。", "Nenhum item corresponde à busca.", "Нет предметов, подходящих под поиск.", "没有符合搜索的物品。"}},
    {{"Name items before identification", "鑑定前顯示物品名稱", "Gegenstände vor der Identifizierung benennen", "Nombrar objetos antes de identificarlos", "Nommer les objets avant identification", "Nomina gli oggetti prima dell’identificazione", "확인 전 아이템 이름 표시", "Nazywaj przedmioty przed identyfikacją", "鑑定前にアイテム名を表示", "Nomear itens antes da identificação", "Называть предметы до опознания", "鉴定前显示物品名称"}},
    {{"Lists every unique and set item on its own row and names it in chat lines and pop-ups. Ticks stay as they are.", "每件暗金與套裝物品各佔一列，並在聊天訊息與彈出文字中顯示其名稱。勾選保持不變。", "Zeigt jeden einzigartigen und Set-Gegenstand in einer eigenen Zeile und nennt ihn in Chatzeilen und Einblendungstexten. Die Haken bleiben unverändert.", "Muestra cada objeto único y de conjunto en su propia fila y lo nombra en las líneas de chat y el texto emergente. Las marcas no cambian.", "Affiche chaque objet unique et de panoplie sur sa propre ligne et le nomme dans les lignes de discussion et le texte à l’écran. Les cases cochées ne changent pas.", "Mostra ogni oggetto unico e set su una riga propria e lo nomina nelle righe in chat e nel testo a schermo. Le spunte restano invariate.", "유니크와 세트 아이템을 각각 한 줄로 나열하고 채팅 메시지와 팝업 텍스트에 이름을 표시합니다. 선택 상태는 바뀌지 않습니다.", "Wyświetla każdy przedmiot unikatowy i zestawowy w osobnym wierszu i podaje jego nazwę w wierszach czatu i tekście powiadomień. Zaznaczenia się nie zmieniają.", "ユニークとセットの各アイテムを個別の行に表示し、チャット表示とポップアップテキストで名前を示します。チェックは変わりません。", "Lista cada item único e de conjunto em sua própria linha e o nomeia nas linhas no chat e no texto na tela. As marcações não mudam.", "Показывает каждый уникальный предмет и предмет комплекта отдельной строкой и называет его в строках чата и всплывающем тексте. Отметки не меняются.", "每件暗金与套装物品各占一行，并在聊天消息和弹出文字中显示其名称。勾选保持不变。"}},
    {{"Enable Drop Markers", "啟用掉落標記", "Beutemarkierungen aktivieren", "Activar marcadores de botín", "Activer les marqueurs de butin", "Attiva indicatori del bottino", "전리품 표시 활성화", "Włącz znaczniki łupów", "ドロップマーカーを有効化", "Ativar marcadores de saque", "Включить метки добычи", "启用掉落标记"}},
    {{"Map Seed", "地圖種子", "Seed", "Semilla", "Graine", "Seme", "지도 시드", "Ziarno", "シード", "Semente", "Сид", "地图种子"}},
    {{"Off", "關閉", "Aus", "Desactivado", "Désactivé", "Disattivato", "꺼짐", "Wył.", "オフ", "Desativado", "Выкл.", "关闭"}},
    {{"Seed: {seed}", "種子：{seed}", "Seed: {seed}", "Semilla: {seed}", "Graine : {seed}", "Seme: {seed}", "시드: {seed}", "Ziarno: {seed}", "シード: {seed}", "Semente: {seed}", "Сид: {seed}", "种子：{seed}"}},
    {{"Copy", "複製", "Kopieren", "Copiar", "Copier", "Copia", "복사", "Kopiuj", "コピー", "Copiar", "Копия", "复制"}},
    {{"Close", "關閉", "Schließen", "Cerrar", "Fermer", "Chiudi", "닫기", "Zamknij", "閉じる", "Fechar", "Закрыть", "关闭"}},
    {{"Not captured", "尚未取得", "Nicht erfasst", "Sin capturar", "Non capturée", "Non rilevato", "기록 없음", "Nie odczytano", "未取得", "Não capturada", "Не получен", "尚未获取"}},
    {{"Enter game", "請進入遊戲", "Spiel betreten", "Entra en una partida", "Entrez dans une partie", "Entra in partita", "게임에 입장하세요", "Wejdź do gry", "ゲームに参加してください", "Entre em um jogo", "Войдите в игру", "请进入游戏"}},
    {{"Delete Saved Seed", "刪除已儲存的種子", "Seed löschen", "Eliminar semilla", "Supprimer la graine", "Elimina seme", "저장된 시드 삭제", "Usuń ziarno", "シードを削除", "Excluir semente", "Удалить сид", "删除已保存的种子"}},
    {{"Delete", "刪除", "Löschen", "Eliminar", "Supprimer", "Elimina", "삭제", "Usuń", "削除", "Excluir", "Удалить", "删除"}},
    {{"Cancel", "取消", "Abbrechen", "Cancelar", "Annuler", "Annulla", "취소", "Anuluj", "中止", "Cancelar", "Отмена", "取消"}},
    {{"Add Map Seed", "新增地圖種子", "Kartenseed hinzufügen", "Añadir semilla de mapa", "Ajouter une graine de carte", "Aggiungi seme mappa", "지도 시드 추가", "Dodaj ziarno mapy", "マップシードを追加", "Adicionar semente do mapa", "Добавить сид карты", "添加地图种子"}},
    {{"Show the last map seed used and copy it.", "顯示並複製上次使用的地圖種子。", "Zeigt den zuletzt verwendeten Kartenseed an und kopiert ihn.", "Muestra la última semilla de mapa usada y permite copiarla.", "Affiche la dernière graine de carte utilisée et permet de la copier.", "Mostra l’ultimo seme mappa usato e permette di copiarlo.", "마지막으로 사용한 지도 시드를 표시하고 복사합니다.", "Pokazuje ostatnio użyte ziarno mapy i pozwala je skopiować.", "最後に使用したマップシードを表示してコピーします。", "Mostra a última semente do mapa usada e permite copiá-la.", "Показывает последний использованный сид карты и позволяет его скопировать.", "显示并复制上次使用的地图种子。"}},
    {{"Name", "名稱", "Name", "Nombre", "Nom", "Nome", "이름", "Nazwa", "名前", "Nome", "Название", "名称"}},
    {{"Seed (Decimal or 0x Hexadecimal)", "種子（十進位或 0x 十六進位）", "Seed (dezimal oder 0x hexadezimal)", "Semilla (decimal o hexadecimal 0x)", "Graine (décimale ou hexadécimale 0x)", "Seme (decimale o esadecimale 0x)", "시드 (10진수 또는 0x 16진수)", "Ziarno (dziesiętnie lub szesnastkowo 0x)", "シード（10進数または0x付き16進数）", "Semente (decimal ou hexadecimal 0x)", "Сид (десятичный или шестнадцатеричный 0x)", "种子（十进制或 0x 十六进制）"}},
    {{"Enter a name", "輸入名稱", "Name eingeben", "Escribe un nombre", "Saisissez un nom", "Inserisci un nome", "이름 입력", "Wpisz nazwę", "名前を入力", "Digite um nome", "Введите название", "输入名称"}},
    {{"Enter a seed", "輸入種子", "Seed eingeben", "Escribe una semilla", "Saisissez une graine", "Inserisci un seme", "시드 입력", "Wpisz ziarno", "シードを入力", "Digite uma semente", "Введите сид", "输入种子"}},
    {{"Add Seed", "新增種子", "Hinzufügen", "Añadir", "Ajouter", "Aggiungi", "시드 추가", "Dodaj", "追加", "Adicionar", "Добавить", "添加种子"}},
    {{"The seed selector is unavailable.", "種子選擇器無法使用。", "Die Seed-Auswahl ist nicht verfügbar.", "El selector de semillas no está disponible.", "Le sélecteur de graines est indisponible.", "Il selettore di semi non è disponibile.", "시드 선택기를 사용할 수 없습니다.", "Wybór ziarna jest niedostępny.", "シード選択は利用できません。", "O seletor de sementes não está disponível.", "Выбор сида недоступен.", "种子选择器不可用。"}},
    {{"Enter a name for this seed.", "請為此種子輸入名稱。", "Gib einen Namen für diesen Seed ein.", "Escribe un nombre para esta semilla.", "Saisissez un nom pour cette graine.", "Inserisci un nome per questo seme.", "이 시드의 이름을 입력하세요.", "Wpisz nazwę tego ziarna.", "このシードの名前を入力してください。", "Digite um nome para esta semente.", "Введите название этого сида.", "请输入此种子的名称。"}},
    {{"The name is too long.", "名稱過長。", "Der Name ist zu lang.", "El nombre es demasiado largo.", "Le nom est trop long.", "Il nome è troppo lungo.", "이름이 너무 깁니다.", "Nazwa jest za długa.", "名前が長すぎます。", "O nome é longo demais.", "Слишком длинное название.", "名称过长。"}},
    {{"That name is reserved.", "此名稱為保留名稱。", "Dieser Name ist reserviert.", "Ese nombre está reservado.", "Ce nom est réservé.", "Questo nome è riservato.", "예약된 이름입니다.", "Ta nazwa jest zastrzeżona.", "その名前は使用できません。", "Esse nome é reservado.", "Это название зарезервировано.", "该名称为保留名称。"}},
    {{"The name contains an unsupported character.", "名稱包含不支援的字元。", "Der Name enthält ein nicht unterstütztes Zeichen.", "El nombre contiene un carácter no admitido.", "Le nom contient un caractère non pris en charge.", "Il nome contiene un carattere non supportato.", "이름에 지원되지 않는 문자가 있습니다.", "Nazwa zawiera nieobsługiwany znak.", "名前に使用できない文字が含まれています。", "O nome contém um caractere não suportado.", "Название содержит недопустимый символ.", "名称包含不支持的字符。"}},
    {{"Enter a seed from 0 to 4294967295, in decimal or 0x hexadecimal.", "請輸入 0 到 4294967295 的種子（十進位或 0x 十六進位）。", "Gib einen Seed von 0 bis 4294967295 ein (dezimal oder 0x hexadezimal).", "Escribe una semilla de 0 a 4294967295 (decimal o hexadecimal 0x).", "Saisissez une graine de 0 à 4294967295 (décimale ou hexadécimale 0x).", "Inserisci un seme da 0 a 4294967295 (decimale o esadecimale 0x).", "0부터 4294967295까지의 시드를 입력하세요 (10진수 또는 0x 16진수).", "Wpisz ziarno od 0 do 4294967295 (dziesiętnie lub szesnastkowo 0x).", "0～4294967295のシードを入力してください（10進数または0x付き16進数）。", "Digite uma semente de 0 a 4294967295 (decimal ou hexadecimal 0x).", "Введите сид от 0 до 4294967295 (десятичный или шестнадцатеричный 0x).", "请输入 0 到 4294967295 的种子（十进制或 0x 十六进制）。"}},
    {{"The seed list is full (maximum 16).", "種子清單已滿（最多 16 個）。", "Die Seed-Liste ist voll (maximal 16).", "La lista de semillas está llena (máximo 16).", "La liste de graines est pleine (16 maximum).", "L’elenco dei semi è pieno (massimo 16).", "시드 목록이 가득 찼습니다 (최대 16개).", "Lista ziaren jest pełna (maksymalnie 16).", "シードリストがいっぱいです（最大16件）。", "A lista de sementes está cheia (máximo de 16).", "Список сидов заполнен (максимум 16).", "种子列表已满（最多 16 个）。"}},
    {{"A seed with that name is already in the list.", "清單中已有同名的種子。", "Ein Seed mit diesem Namen ist bereits in der Liste.", "Ya hay una semilla con ese nombre en la lista.", "Une graine portant ce nom est déjà dans la liste.", "Nell’elenco c’è già un seme con questo nome.", "같은 이름의 시드가 이미 목록에 있습니다.", "Ziarno o tej nazwie jest już na liście.", "同じ名前のシードがすでにリストにあります。", "Já existe uma semente com esse nome na lista.", "Сид с таким названием уже есть в списке.", "列表中已有同名的种子。"}},
    {{"The seed could not be saved to the MapSense settings file.", "無法將種子儲存到 MapSense 設定檔。", "Der Seed konnte nicht in der MapSense-Einstellungsdatei gespeichert werden.", "No se pudo guardar la semilla en el archivo de ajustes de MapSense.", "La graine n’a pas pu être enregistrée dans le fichier de paramètres de MapSense.", "Impossibile salvare il seme nel file delle impostazioni di MapSense.", "MapSense 설정 파일에 시드를 저장하지 못했습니다.", "Nie udało się zapisać ziarna w pliku ustawień MapSense.", "MapSenseの設定ファイルにシードを保存できませんでした。", "Não foi possível salvar a semente no arquivo de configurações do MapSense.", "Не удалось сохранить сид в файле настроек MapSense.", "无法将种子保存到 MapSense 设置文件。"}},
    // English in every language.
    {{"Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips", "Ground Item Tooltips"}},
    {{"Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground", "Show item tooltips on the ground"}},
    {{"Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip.", "Hold Ctrl over an item on the ground, or over its name, to see its full tooltip."}},
    {{"Map Marker", "Map Marker", "Map Marker", "Map Marker", "Map Marker", "Map Marker", "Map Marker", "Map Marker", "Map Marker", "Map Marker", "Map Marker", "Map Marker"}},
    {{"A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground.", "A marker on the automap while the item lies on the ground."}},
    {{"Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors", "Map marker shapes and colors"}},
    {{"Runes", "Runes", "Runes", "Runes", "Runes", "Runes", "Runes", "Runes", "Runes", "Runes", "Runes", "Runes"}},
    {{"Other items", "Other items", "Other items", "Other items", "Other items", "Other items", "Other items", "Other items", "Other items", "Other items", "Other items", "Other items"}},
    {{"Unique items", "Unique items", "Unique items", "Unique items", "Unique items", "Unique items", "Unique items", "Unique items", "Unique items", "Unique items", "Unique items", "Unique items"}},
    {{"Set items", "Set items", "Set items", "Set items", "Set items", "Set items", "Set items", "Set items", "Set items", "Set items", "Set items", "Set items"}},
    {{"Triangle", "Triangle", "Triangle", "Triangle", "Triangle", "Triangle", "Triangle", "Triangle", "Triangle", "Triangle", "Triangle", "Triangle"}},
    {{"Diamond", "Diamond", "Diamond", "Diamond", "Diamond", "Diamond", "Diamond", "Diamond", "Diamond", "Diamond", "Diamond", "Diamond"}},
    {{"Star", "Star", "Star", "Star", "Star", "Star", "Star", "Star", "Star", "Star", "Star", "Star"}},
    {{"Hexagon", "Hexagon", "Hexagon", "Hexagon", "Hexagon", "Hexagon", "Hexagon", "Hexagon", "Hexagon", "Hexagon", "Hexagon", "Hexagon"}},
}};

static_assert(TextCatalog.size() == UiTextCount);

std::atomic<UiLanguage> ActiveLanguage{UiLanguage::English};

[[nodiscard]] constexpr auto LanguageIndex(UiLanguage language) noexcept
        -> std::size_t {
    const auto index = static_cast<std::size_t>(language);
    return index < UiLanguageCount ? index : 0U;
}

[[nodiscard]] auto Utf8Valid(std::string_view text) noexcept -> bool {
    std::size_t index{};
    while (index < text.size()) {
        const auto first = static_cast<unsigned char>(text[index]);
        if (first <= 0x7FU) {
            ++index;
            continue;
        }
        std::size_t continuationCount{};
        std::uint32_t value{};
        std::uint32_t minimum{};
        if ((first & 0xE0U) == 0xC0U) {
            continuationCount = 1U;
            value = first & 0x1FU;
            minimum = 0x80U;
        } else if ((first & 0xF0U) == 0xE0U) {
            continuationCount = 2U;
            value = first & 0x0FU;
            minimum = 0x800U;
        } else if ((first & 0xF8U) == 0xF0U) {
            continuationCount = 3U;
            value = first & 0x07U;
            minimum = 0x10000U;
        } else {
            return false;
        }
        if (index + continuationCount >= text.size()) return false;
        for (std::size_t part = 1U; part <= continuationCount; ++part) {
            const auto byte = static_cast<unsigned char>(text[index + part]);
            if ((byte & 0xC0U) != 0x80U) return false;
            value = (value << 6U) | (byte & 0x3FU);
        }
        if (value < minimum || value > 0x10FFFFU
            || (value >= 0xD800U && value <= 0xDFFFU)) {
            return false;
        }
        index += continuationCount + 1U;
    }
    return true;
}

[[nodiscard]] auto FindUiLanguageFingerprint(
        std::string_view text) noexcept -> const LanguageFingerprint* {
    for (const auto& fingerprint : LanguageFingerprints) {
        if (fingerprint.text == text) return &fingerprint;
    }
    return nullptr;
}

} // namespace

auto DetectUiLanguageFromFingerprint(
        std::string_view defenseFormat) noexcept -> UiLanguage {
    const auto* const fingerprint = FindUiLanguageFingerprint(defenseFormat);
    return fingerprint != nullptr
        ? fingerprint->language
        : UiLanguage::English;
}

auto RefreshUiLanguage(const D2RL::PluginContext* context) noexcept -> bool {
    if (context == nullptr) return false;
    RuffnecKk::Localization::Service service;
    if (!service.Bind(context)) return false;

    std::array<char, 128> buffer{};
    std::uint32_t required{};
    const auto result = service.GetStringByKey(
        context,
        "ItemStats1h",
        "d2r:ItemStats1h",
        buffer.data(),
        static_cast<std::uint32_t>(buffer.size()),
        &required);
    if (result != D2RL::Localization::Result::Success
        || required == 0U || required > buffer.size()
        || buffer[required - 1U] != '\0') {
        return false;
    }

    const auto* const fingerprint = FindUiLanguageFingerprint(
        std::string_view(buffer.data(), required - 1U));
    // LocalizationService is published before D2R's language tables are
    // populated and may temporarily echo ItemStats1h while reporting Success.
    // Accept only one of D2R's exact translated defense formats so an early
    // key echo cannot permanently select English for a non-English client.
    if (fingerprint == nullptr) return false;

    ActiveLanguage.store(fingerprint->language, std::memory_order_release);
    return true;
}

void ResetUiLanguage() noexcept {
    ActiveLanguage.store(UiLanguage::English, std::memory_order_release);
}

auto CurrentUiLanguage() noexcept -> UiLanguage {
    return ActiveLanguage.load(std::memory_order_acquire);
}

auto UiLanguageCode(UiLanguage language) noexcept -> std::string_view {
    constexpr std::array Codes{
        std::string_view{"enUS"},
        std::string_view{"zhTW"},
        std::string_view{"deDE"},
        std::string_view{"esES/esMX"},
        std::string_view{"frFR"},
        std::string_view{"itIT"},
        std::string_view{"koKR"},
        std::string_view{"plPL"},
        std::string_view{"jaJP"},
        std::string_view{"ptBR"},
        std::string_view{"ruRU"},
        std::string_view{"zhCN"},
    };
    return Codes[LanguageIndex(language)];
}

auto UiText(UiTextId id, UiLanguage language) noexcept -> const char* {
    const auto textIndex = static_cast<std::size_t>(id);
    if (textIndex >= TextCatalog.size()) return "";
    return TextCatalog[textIndex][LanguageIndex(language)];
}

auto UiText(UiTextId id) noexcept -> const char* {
    return UiText(id, CurrentUiLanguage());
}

auto UiLocalizationCatalogIsComplete() noexcept -> bool {
    for (const auto& translation : TextCatalog) {
        for (const auto* text : translation) {
            if (text == nullptr || text[0] == '\0' || !Utf8Valid(text)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace RuffnecKk::MapSense
