// 必要なヘッダー
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <vector>
#include <map>
#include <sstream>
#include <cmath> // std::pow を使用するために追加
#include "sqlite3.h"
#include <ctime>     // 時刻取得用
#include <shlobj.h>    // SHGetKnownFolderPath 用
#include <filesystem>  // フォルダ作成・パス結合 用
#include "resource.h"  // フォルダ作成・パス結合 用

// UIコントロール用のID定義
#define ID_BTN_START  1001
#define ID_BTN_SUBMIT 1002
#define ID_BTN_HISTORY 1003
#define ID_BTN_BACK   1004

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

// アプリケーションの状態
enum class AppState {
    Title,          // タイトル（設定）画面
    History,        // 履歴画面
    Countdown,      // 3,2,1 カウントダウン
    Flashing,       // 出題中
    Blank,          // ← 【追加】数字と数字の間の空白時間
    InputWaiting,   // 解答入力待ち
    Result          // 結果表示
};

// 履歴キー（桁数, 口数, 速度）
struct HistoryKey {
    int digits;
    int count;
    float speed;
    bool operator<(const HistoryKey& other) const {
        if (digits != other.digits) return digits < other.digits;
        if (count != other.count) return count < other.count;
        return speed < other.speed;
    }
};

// 履歴データ
struct HistoryData {
    int total = 0;
    int correct = 0;
};

// 多言語対応 (国際化) システム - リソースファイル版
struct I18n {
    static HINSTANCE hInst;

    // 初期化時にインスタンスハンドルを受け取る
    static void Init(HINSTANCE hInstance) {
        hInst = hInstance;
    }

    // リソースから文字列を取得する (Windowsが自動で現在の言語を選択してくれる！)
    static std::wstring Get(UINT id) {
        wchar_t buf[256];
        int len = LoadStringW(hInst, id, buf, 256);
        if (len > 0) return std::wstring(buf, len);
        return L""; // 失敗時は空文字
    }

    static const wchar_t* GetFontFamily() {
        LANGID langId = GetThreadUILanguage();
        WORD primaryLang = PRIMARYLANGID(langId);
        if (primaryLang == LANG_ENGLISH) return L"Segoe UI";
        if (primaryLang == LANG_KOREAN) return L"Malgun Gothic";
        if (primaryLang == LANG_CHINESE) {
            WORD subLang = SUBLANGID(langId);
            if (subLang == SUBLANG_CHINESE_SIMPLIFIED || subLang == SUBLANG_CHINESE_SINGAPORE) return L"Microsoft YaHei";
            return L"Microsoft JhengHei";
        }
        return L"Meiryo";
    }
};
HINSTANCE I18n::hInst = NULL;

class FlashAnzanApp {
private:
    HWND m_hwnd;
    ID2D1Factory* m_pD2DFactory;
    ID2D1HwndRenderTarget* m_pRenderTarget;
    IDWriteFactory* m_pDWriteFactory;
    IDWriteTextFormat* m_pTextFormatTitle;  // タイトル用 (大)
    IDWriteTextFormat* m_pTextFormatLabel;  // ラベル・設定用 (中)
    IDWriteTextFormat* m_pTextFormatFlash;  // 出題用 (巨大)
    IDWriteTextFormat* m_pTextFormatHistory;
    ID2D1SolidColorBrush* m_pBlackBrush;

    AppState m_state;

    // UIコントロールのハンドル
    HWND m_hComboDigits, m_hComboCount, m_hComboSpeed;
    HWND m_hBtnStart, m_hBtnHistory, m_hBtnBack;
    HWND m_hEditAnswer, m_hBtnSubmit;

    // ゲームデータ
    int m_currentDigits;
    int m_currentCount;
    float m_currentSpeed;
    std::vector<int> m_numbers;
    int m_correctAnswer;

    // 進行状態
    int m_flashIndex;
    int m_countdownValue;

    // 履歴データ
    std::map<HistoryKey, HistoryData> m_history;

    int m_userAnswer;
    bool m_isCorrect;
    ID2D1SolidColorBrush* m_pRedBrush = nullptr;
    ID2D1SolidColorBrush* m_pBlueBrush = nullptr;

    sqlite3* m_db = nullptr;

    double m_timeAccumulator = 0.0; // 経過時間を正確に蓄積する変数

    ID2D1SolidColorBrush* m_pBarBrush = nullptr;  // 棒グラフの色
    ID2D1SolidColorBrush* m_pAxisBrush = nullptr; // グラフの軸の色
    ID2D1SolidColorBrush* m_pWhiteBrush = nullptr; // 大会仕様のフラッシュ文字色（白）

    HFONT hFont = NULL;

    // Direct2Dのリソースを作成する
    void CreateDeviceResources() {
        if (!m_pRenderTarget && m_hwnd != NULL) {
            RECT rc;
            GetClientRect(m_hwnd, &rc);
            D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);

            m_pD2DFactory->CreateHwndRenderTarget(
                D2D1::RenderTargetProperties(),
                D2D1::HwndRenderTargetProperties(m_hwnd, size),
                &m_pRenderTarget);

            if (m_pRenderTarget) {
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &m_pBlackBrush);
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Red), &m_pRedBrush);
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Blue), &m_pBlueBrush);
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Coral), &m_pBarBrush);
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Gray), &m_pAxisBrush);
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &m_pWhiteBrush);
            }
        }
    }

    // Direct2Dのリソースを破棄する
    void DiscardDeviceResources() {
        if (m_pTextFormatTitle) { m_pTextFormatTitle->Release(); m_pTextFormatTitle = nullptr; }
        if (m_pTextFormatLabel) { m_pTextFormatLabel->Release(); m_pTextFormatLabel = nullptr; }
        if (m_pTextFormatFlash) { m_pTextFormatFlash->Release(); m_pTextFormatFlash = nullptr; }
        if (m_pTextFormatHistory) { m_pTextFormatHistory->Release(); m_pTextFormatHistory = nullptr; }
        if (m_pBlackBrush) { m_pBlackBrush->Release(); m_pBlackBrush = nullptr; }
        if (m_pRedBrush) { m_pRedBrush->Release(); m_pRedBrush = nullptr; }
        if (m_pBlueBrush) { m_pBlueBrush->Release(); m_pBlueBrush = nullptr; }
        if (m_pBarBrush) { m_pBarBrush->Release(); m_pBarBrush = nullptr; }
        if (m_pAxisBrush) { m_pAxisBrush->Release(); m_pAxisBrush = nullptr; }
        if (m_pWhiteBrush) { m_pWhiteBrush->Release(); m_pWhiteBrush = nullptr; }
        if (m_pRenderTarget) { m_pRenderTarget->Release(); m_pRenderTarget = nullptr; }
    }

    // UIコントロールを作成する
    // UIコントロールを作成する
    void CreateControls(HINSTANCE hInstance) {
        hFont = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            I18n::GetFontFamily());

        m_hComboDigits = CreateWindowEx(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 220, 220, 100, 200, m_hwnd, NULL, hInstance, NULL);
        m_hComboCount = CreateWindowEx(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 350, 220, 100, 200, m_hwnd, NULL, hInstance, NULL);
        m_hComboSpeed = CreateWindowEx(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 480, 220, 100, 200, m_hwnd, NULL, hInstance, NULL);

        // ボタン類
        m_hBtnStart = CreateWindowEx(0, L"BUTTON", I18n::Get(IDS_BTN_START).c_str(), WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 300, 300, 200, 50, m_hwnd, (HMENU)ID_BTN_START, hInstance, NULL);
        m_hBtnHistory = CreateWindowEx(0, L"BUTTON", I18n::Get(IDS_BTN_HISTORY).c_str(), WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 300, 370, 200, 50, m_hwnd, (HMENU)ID_BTN_HISTORY, hInstance, NULL);
        m_hBtnBack = CreateWindowEx(0, L"BUTTON", I18n::Get(IDS_BTN_BACK).c_str(), WS_CHILD | BS_PUSHBUTTON, 300, 480, 200, 50, m_hwnd, (HMENU)ID_BTN_BACK, hInstance, NULL);

        // 解答入力
        m_hEditAnswer = CreateWindowEx(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | ES_NUMBER | ES_AUTOHSCROLL | ES_CENTER, 300, 220, 200, 40, m_hwnd, NULL, hInstance, NULL);
        m_hBtnSubmit = CreateWindowEx(0, L"BUTTON", I18n::Get(IDS_BTN_SUBMIT).c_str(), WS_CHILD | BS_PUSHBUTTON, 300, 300, 200, 50, m_hwnd, (HMENU)ID_BTN_SUBMIT, hInstance, NULL);

        SendMessage(m_hComboDigits, WM_SETFONT, (WPARAM)hFont, FALSE);
        SendMessage(m_hComboCount, WM_SETFONT, (WPARAM)hFont, FALSE);
        SendMessage(m_hComboSpeed, WM_SETFONT, (WPARAM)hFont, FALSE);
        SendMessage(m_hBtnStart, WM_SETFONT, (WPARAM)hFont, FALSE);
        SendMessage(m_hBtnHistory, WM_SETFONT, (WPARAM)hFont, FALSE);
        SendMessage(m_hBtnBack, WM_SETFONT, (WPARAM)hFont, FALSE);
        SendMessage(m_hEditAnswer, WM_SETFONT, (WPARAM)hFont, FALSE);
        SendMessage(m_hBtnSubmit, WM_SETFONT, (WPARAM)hFont, FALSE);

        // 1. 桁数の選択肢を追加
        for (int i = 1; i <= 5; ++i) {
            std::wstring str = std::to_wstring(i) + I18n::Get(IDS_UNIT_DIGIT);
            SendMessage(m_hComboDigits, CB_ADDSTRING, 0, (LPARAM)str.c_str());
        }
        SendMessage(m_hComboDigits, CB_SETCURSEL, 2, 0);

        // 2. 口数の選択肢を追加
        const int counts[] = { 5, 10, 15, 20, 25 };
        for (int i = 0; i < 5; ++i) {
            std::wstring str = std::to_wstring(counts[i]) + I18n::Get(IDS_UNIT_COUNT);
            SendMessage(m_hComboCount, CB_ADDSTRING, 0, (LPARAM)str.c_str());
        }
        SendMessage(m_hComboCount, CB_SETCURSEL, 0, 0);

        // 3. 表示速度の選択肢を追加
        const float speedVals[] = { 1.0f, 0.5f, 0.3f, 0.2f, 0.1f };
        for (int i = 0; i < 5; ++i) {
            wchar_t buf[32];
            swprintf_s(buf, 32, L"%.1f", speedVals[i]);
            std::wstring str = std::wstring(buf) + I18n::Get(IDS_UNIT_SEC);
            SendMessage(m_hComboSpeed, CB_ADDSTRING, 0, (LPARAM)str.c_str());
        }
        SendMessage(m_hComboSpeed, CB_SETCURSEL, 1, 0);
    }

    // 起動時にデータベースから履歴を読み込む
    void LoadHistoryFromDB() {
        const char* sql = "SELECT Digits, Count, Speed, IsCorrect FROM History;";
        sqlite3_stmt* stmt;

        if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, 0) == SQLITE_OK) {
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                int digits = sqlite3_column_int(stmt, 0);
                int count = sqlite3_column_int(stmt, 1);
                float speed = static_cast<float>(sqlite3_column_double(stmt, 2));
                int isCorrect = sqlite3_column_int(stmt, 3);

                // 読み込んだデータをメモリ上のマップ(m_history)に復元
                HistoryKey key = { digits, count, speed };
                m_history[key].total++;
                if (isCorrect) {
                    m_history[key].correct++;
                }
            }
            sqlite3_finalize(stmt);
        }
    }

    // プレイ終了時に結果をデータベースに保存する
    void SaveHistoryToDB(int digits, int count, float speed, bool isCorrect) {
        if (!m_db) return;

        // 現在の日時を取得して文字列化 (YYYY-MM-DD HH:MM:SS)
        time_t now = time(0);
        struct tm tstruct;
        localtime_s(&tstruct, &now);
        char timeBuf[80];
        strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", &tstruct);

        // データベースに挿入 (INSERT)
        const char* sql = "INSERT INTO History (PlayDate, Digits, Count, Speed, IsCorrect) VALUES (?, ?, ?, ?, ?);";
        sqlite3_stmt* stmt;

        if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, 0) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, timeBuf, -1, SQLITE_STATIC);
            sqlite3_bind_int(stmt, 2, digits);
            sqlite3_bind_int(stmt, 3, count);
            sqlite3_bind_double(stmt, 4, speed);
            sqlite3_bind_int(stmt, 5, isCorrect ? 1 : 0);

            sqlite3_step(stmt);
            sqlite3_finalize(stmt);
        }
    }

    // データベースの保存先パス（AppData\Local\FlashAnzan\）を取得・生成する
    std::wstring GetDatabasePath() {
        PWSTR path = NULL;
        // LocalAppData (C:\Users\<ユーザー名>\AppData\Local) のパスを取得
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &path))) {
            std::filesystem::path dbPath(path);
            CoTaskMemFree(path); // 取得したメモリを解放

            // アプリ用のサブフォルダを追加
            dbPath /= L"FlashAnzan";

            // フォルダが存在しない場合は作成する
            std::error_code ec;
            std::filesystem::create_directories(dbPath, ec);

            // データベースファイル名を結合
            dbPath /= L"flash_anzan_history.db";

            return dbPath.wstring();
        }

        // 万が一取得に失敗した場合はカレントディレクトリ（フォールバック）
        return L"flash_anzan_history.db";
    }

    void UpdateGameLogic(double deltaTime) {
        m_timeAccumulator += deltaTime;

        // ▼ 速度から表示時間と空白時間を計算
        // 基本は設定速度の30%を空白にするが、最大でも0.05秒に制限する（間延びを防ぐため）
        double blankTime = m_currentSpeed * 0.3;
        if (blankTime > 0.05) blankTime = 0.05;
        double flashTime = m_currentSpeed - blankTime;

        // 目標時間の決定
        double targetTime = 1.0;
        if (m_state == AppState::Countdown) {
            targetTime = 1.0;
        }
        else if (m_state == AppState::Flashing) {
            targetTime = flashTime;
        }
        else if (m_state == AppState::Blank) {
            targetTime = blankTime;
        }

        if (m_timeAccumulator >= targetTime) {
            // 超過した分の時間を残すことで、塵積もりの誤差（ドリフト）を完全に防ぐ
            m_timeAccumulator -= targetTime;

            if (m_state == AppState::Countdown) {
                m_countdownValue--;
                if (m_countdownValue <= 0) {
                    m_flashIndex = 0;
                    m_timeAccumulator = 0.0; // 出題開始時にタイマーをリセット
                    ChangeState(AppState::Flashing);
                }
            }
            else if (m_state == AppState::Flashing) {
                // UIの表示/非表示の切り替えがないため、ChangeState関数は使わず直接状態を変える(高速化)
                m_state = AppState::Blank;
            }
            else if (m_state == AppState::Blank) {
                m_flashIndex++;
                if (m_flashIndex >= m_currentCount) {
                    ChangeState(AppState::InputWaiting);
                }
                else {
                    // 次の出題へ
                    m_state = AppState::Flashing;
                }
            }

            // 画面を更新する
            InvalidateRect(m_hwnd, NULL, FALSE);
        }
    }

    // デモ用データをデータベースに挿入する関数（データが空のときのみ実行）
    void GenerateDemoDataIfEmpty() {
        const char* checkSql = "SELECT COUNT(*) FROM History;";
        sqlite3_stmt* stmt;
        int count = 0;

        if (sqlite3_prepare_v2(m_db, checkSql, -1, &stmt, 0) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                count = sqlite3_column_int(stmt, 0);
            }
            sqlite3_finalize(stmt);
        }

        // すでにデータが存在する場合は何もしない（ユーザーの邪魔をしない）
        if (count > 0) return;

        // 大量挿入を高速化するためにトランザクションを開始
        sqlite3_exec(m_db, "BEGIN TRANSACTION;", 0, 0, 0);

        const char* insertSql = "INSERT INTO History (PlayDate, Digits, Count, Speed, IsCorrect) VALUES (?, ?, ?, ?, ?);";
        sqlite3_stmt* insertStmt;
        sqlite3_prepare_v2(m_db, insertSql, -1, &insertStmt, 0);

        // リアルなデータセットを生成するためのヘルパー関数
        auto addData = [&](const char* dateStr, int digits, int numCount, float speed, int totalPlays, double correctRate) {
            int correctPlays = static_cast<int>(totalPlays * correctRate);
            for (int i = 0; i < totalPlays; ++i) {
                sqlite3_bind_text(insertStmt, 1, dateStr, -1, SQLITE_STATIC);
                sqlite3_bind_int(insertStmt, 2, digits);
                sqlite3_bind_int(insertStmt, 3, numCount);
                sqlite3_bind_double(insertStmt, 4, speed);
                sqlite3_bind_int(insertStmt, 5, (i < correctPlays) ? 1 : 0);
                sqlite3_step(insertStmt);
                sqlite3_reset(insertStmt);
            }
            };

        // ▼ リアルな学習履歴のシミュレーション ▼
        // 初級: 2桁 10口 1.0秒 (20回プレイ, 95%正解)
        addData("2023-10-01 10:00:00", 2, 10, 1.0f, 20, 0.95);

        // 中級: 3桁 10口 0.5秒 (30回プレイ, 80%正解)
        addData("2023-10-05 12:30:00", 3, 10, 0.5f, 30, 0.80);

        // 中上級: 3桁 15口 0.3秒 (40回プレイ, 65%正解)
        addData("2023-10-10 15:15:00", 3, 15, 0.3f, 40, 0.65);

        // 上級: 4桁 10口 0.3秒 (25回プレイ, 40%正解) - ここで壁にぶつかる
        addData("2023-10-15 20:00:00", 4, 10, 0.3f, 25, 0.40);

        // 超上級: 4桁 20口 0.2秒 (15回プレイ, 20%正解)
        addData("2023-10-20 09:45:00", 4, 20, 0.2f, 15, 0.20);

        // 達人クラス: 5桁 20口 0.1秒 (10回プレイ, 10%正解) - 記念受験レベル
        addData("2023-10-25 18:00:00", 5, 20, 0.1f, 10, 0.10);

        sqlite3_finalize(insertStmt);
        sqlite3_exec(m_db, "COMMIT;", 0, 0, 0); // 変更を確定
    }

public:
    FlashAnzanApp() : m_hwnd(NULL), m_pD2DFactory(NULL), m_pRenderTarget(NULL),
        m_pDWriteFactory(NULL), m_pTextFormatTitle(NULL), m_pTextFormatLabel(NULL), m_pTextFormatFlash(NULL), m_pTextFormatHistory(NULL), m_pBlackBrush(NULL),
        m_state(AppState::Title) {}

    ~FlashAnzanApp() {
        DeleteObject(hFont);
        DiscardDeviceResources();
        if (m_db) {
            sqlite3_close(m_db);
        }

        // ▼▼ ここを追加: ファクトリの解放 ▼▼
        if (m_pDWriteFactory) { m_pDWriteFactory->Release(); m_pDWriteFactory = nullptr; }
        if (m_pD2DFactory) { m_pD2DFactory->Release(); m_pD2DFactory = nullptr; }
        // ▲▲ ここを追加 ▲▲
    }

    // ウィンドウ作成とUI初期化
    bool Initialize(HINSTANCE hInstance, HWND hwnd) {
        m_hwnd = hwnd; // 外部で作ったウィンドウをアプリクラスに紐づける

        srand(static_cast<unsigned int>(time(nullptr)));

        // ▼▼ ここを修正: データベースの初期化 ▼▼
        std::wstring dbPath = GetDatabasePath();

        // sqlite3_open16 を使って、ワイド文字列(UTF-16)のパスで開く
        int rc = sqlite3_open16(dbPath.c_str(), &m_db);

        if (rc == SQLITE_OK) {
            // テーブルが存在しなければ作成する (日時、設定、正誤を保存)
            const char* sql = "CREATE TABLE IF NOT EXISTS History ("
                "Id INTEGER PRIMARY KEY AUTOINCREMENT, "
                "PlayDate TEXT, "
                "Digits INTEGER, "
                "Count INTEGER, "
                "Speed REAL, "
                "IsCorrect INTEGER);";
            sqlite3_exec(m_db, sql, 0, 0, 0);
#ifdef _DEBUG
            GenerateDemoDataIfEmpty();
#endif
            // 過去のデータを読み込んで m_history に反映
            LoadHistoryFromDB();
        }

        // 2. Direct2D / DirectWrite ファクトリの作成
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_pD2DFactory);
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&m_pDWriteFactory));

        m_pDWriteFactory->CreateTextFormat(
            L"メイリオ", NULL, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 40.0f, L"ja-jp", &m_pTextFormatTitle);
        m_pTextFormatTitle->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormatTitle->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // ラベル用 (30.0f -> 24.0f に縮小)
        m_pDWriteFactory->CreateTextFormat(
            L"メイリオ", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 24.0f, L"ja-jp", &m_pTextFormatLabel);
        m_pTextFormatLabel->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormatLabel->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // 出題用 (変更なし: 120.0f)
        m_pDWriteFactory->CreateTextFormat(
            L"メイリオ", NULL, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 120.0f, L"ja-jp", &m_pTextFormatFlash);
        m_pTextFormatFlash->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormatFlash->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // 履歴用 (20.0f -> 16.0f に縮小)
        m_pDWriteFactory->CreateTextFormat(
            L"メイリオ", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 16.0f, L"ja-jp", &m_pTextFormatHistory);
        m_pTextFormatHistory->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormatHistory->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

        // 3. Win32 コントロールの作成
        CreateControls(hInstance);

        ChangeState(AppState::Title);
        return true;
    }

    void RunMessageLoop() {
        MSG msg = {};
        LARGE_INTEGER freq, lastTime, currentTime;

        // CPUの高精度タイマーの周波数を取得
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&lastTime);

        while (msg.message != WM_QUIT) {
            // PeekMessageを使うことで、Windowsの処理待ちをせずにループを全力で回す
            if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {

                // ▼▼ ここを追加: Enterキーで解答を送信する処理 ▼▼
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
                    // 現在の画面が「解答入力待ち」で、かつカーソルが入力欄にある場合
                    if (m_state == AppState::InputWaiting && GetFocus() == m_hEditAnswer) {
                        SubmitAnswer(); // 解答処理を実行
                        continue;       // これ以上キー入力として処理しない（Windows標準の「ポン」というエラー音も防げます）
                    }
                }
                // ▲▲ ここを追加 ▲▲

                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
            else {
                // 現在の時刻を取得し、前回からの経過時間(秒)を計算
                QueryPerformanceCounter(&currentTime);
                double deltaTime = static_cast<double>(currentTime.QuadPart - lastTime.QuadPart) / freq.QuadPart;
                lastTime = currentTime;

                // カウントダウン中か出題中のみ、厳密な時間更新を行う
                if (m_state == AppState::Countdown || m_state == AppState::Flashing || m_state == AppState::Blank) {
                    UpdateGameLogic(deltaTime);
                }
                else {
                    // それ以外の画面ではCPUの無駄遣いを防ぐため1ミリ秒休む
                    Sleep(1);
                }
            }
        }
    }

    // 状態遷移とUIの表示・非表示切り替え
    void ChangeState(AppState newState) {
        m_state = newState;
        // すべてのコントロールを一旦隠す
        ShowWindow(m_hComboDigits, SW_HIDE); ShowWindow(m_hComboCount, SW_HIDE);
        ShowWindow(m_hComboSpeed, SW_HIDE); ShowWindow(m_hBtnStart, SW_HIDE);
        ShowWindow(m_hBtnHistory, SW_HIDE); ShowWindow(m_hBtnBack, SW_HIDE);
        ShowWindow(m_hEditAnswer, SW_HIDE); ShowWindow(m_hBtnSubmit, SW_HIDE);

        switch (m_state) {
        case AppState::Title:
            ShowWindow(m_hComboDigits, SW_SHOW); ShowWindow(m_hComboCount, SW_SHOW);
            ShowWindow(m_hComboSpeed, SW_SHOW); ShowWindow(m_hBtnStart, SW_SHOW);
            ShowWindow(m_hBtnHistory, SW_SHOW);
            SetFocus(m_hBtnStart);
            break;
        case AppState::InputWaiting:
            ShowWindow(m_hEditAnswer, SW_SHOW); ShowWindow(m_hBtnSubmit, SW_SHOW);
            SetWindowText(m_hEditAnswer, L"");
            SetFocus(m_hEditAnswer);
            break;
        case AppState::History:
        case AppState::Result:
            ShowWindow(m_hBtnBack, SW_SHOW);
            SetFocus(m_hBtnBack);
            break;
        }
        InvalidateRect(m_hwnd, NULL, FALSE);
    }

    // ゲーム開始処理
    void StartGame() {

        // 桁数の取得 (インデックス0が1桁なので +1 する)
        int digitIndex = static_cast<int>(SendMessage(m_hComboDigits, CB_GETCURSEL, 0, 0));
        m_currentDigits = digitIndex + 1;

        // 口数の取得 (インデックスから実際の数値を配列で取得)
        int countIndex = static_cast<int>(SendMessage(m_hComboCount, CB_GETCURSEL, 0, 0));
        const int countValues[] = { 5, 10, 15, 20, 25 };
        m_currentCount = countValues[countIndex];

        // 速度の取得 (インデックスに合わせて実際の秒数を配列から取得)
        int speedIndex = static_cast<int>(SendMessage(m_hComboSpeed, CB_GETCURSEL, 0, 0));
        float speedValues[] = { 1.0f, 0.5f, 0.3f, 0.2f, 0.1f };
        m_currentSpeed = speedValues[speedIndex];

        // 問題生成
        m_numbers.clear();
        m_correctAnswer = 0;
        int minVal = static_cast<int>(std::pow(10, m_currentDigits - 1));
        int maxVal = static_cast<int>(std::pow(10, m_currentDigits)) - 1;

        for (int i = 0; i < m_currentCount; ++i) {
            int num = minVal + rand() % (maxVal - minVal + 1);
            m_numbers.push_back(num);
            m_correctAnswer += num;
        }

        m_countdownValue = 3;
        m_timeAccumulator = 0.0; // 高精度タイマーをリセット
        ChangeState(AppState::Countdown);
    }

    // 答え合わせ
    void SubmitAnswer() {
        wchar_t buf[256];
        GetWindowText(m_hEditAnswer, buf, 256);
        m_userAnswer = _wtoi(buf); // ユーザーの入力を数値に変換して保存

        // 履歴データ用のキーを作成
        HistoryKey key = { m_currentDigits, m_currentCount, m_currentSpeed };
        m_history[key].total++; // 挑戦回数を+1

        if (m_userAnswer == m_correctAnswer) {
            m_history[key].correct++; // 正解回数を+1
            m_isCorrect = true;       // 正解フラグをON
        }
        else {
            m_isCorrect = false;      // 正解フラグをOFF
        }

        SaveHistoryToDB(m_currentDigits, m_currentCount, m_currentSpeed, m_isCorrect);

        ChangeState(AppState::Result);
    }

    // Direct2D 描画処理
    void OnRender() {
        CreateDeviceResources();
        m_pRenderTarget->BeginDraw();

        if (m_state == AppState::Countdown || m_state == AppState::Flashing || m_state == AppState::Blank) {
            // 大会仕様の深い青 (RGB: 0.0, 0.15, 0.4)
            m_pRenderTarget->Clear(D2D1::ColorF(0.0f, 0.15f, 0.4f));
        }
        else {
            // メニューや履歴画面を目に優しい中間色（淡いブルーグレー）にする
            // RGB: 0.85(赤), 0.92(緑), 0.98(青)
            m_pRenderTarget->Clear(D2D1::ColorF(0.5f, 0.65f, 0.85f));
        }

        D2D1_SIZE_F rtSize = m_pRenderTarget->GetSize();
        D2D1_RECT_F fullRect = D2D1::RectF(0, 0, rtSize.width, rtSize.height);

        std::wstring textToDraw = L"";

        // ▼▼ ここを修正 ▼▼
        switch (m_state) {
        case AppState::Title:
        {
            D2D1_RECT_F titleRect = fullRect;
            titleRect.bottom = 120.0f;
            std::wstring title = I18n::Get(IDS_APP_TITLE);
            m_pRenderTarget->DrawText(title.c_str(), static_cast<UINT32>(title.length()), m_pTextFormatTitle, titleRect, m_pBlackBrush);

            D2D1_RECT_F configRect = fullRect;
            configRect.top = 130.0f;
            configRect.bottom = 170.0f;
            std::wstring setting = I18n::Get(IDS_LABEL_SETTINGS);
            m_pRenderTarget->DrawText(setting.c_str(), static_cast<UINT32>(setting.length()), m_pTextFormatLabel, configRect, m_pBlackBrush);
        }
        break;
        case AppState::Countdown:
        {
            // カウントダウン (巨大フォント、中央)
            std::wstring text = std::to_wstring(m_countdownValue);
            // ▼▼ m_pBlackBrush を m_pWhiteBrush に変更 ▼▼
            m_pRenderTarget->DrawText(text.c_str(), 1, m_pTextFormatFlash, fullRect, m_pWhiteBrush);
        }
        break;
        case AppState::Flashing:
        {
            // 出題数字 (巨大フォント、中央)
            std::wstring text = std::to_wstring(m_numbers[m_flashIndex]);
            // ▼▼ m_pBlackBrush を m_pWhiteBrush に変更 ▼▼
            m_pRenderTarget->DrawText(text.c_str(), static_cast<UINT32>(text.length()), m_pTextFormatFlash, fullRect, m_pWhiteBrush);
        }
        break;
        case AppState::Blank:
        {
            // 何も描画しない（真っ白な背景だけが表示される）
        }
        break;
        case AppState::InputWaiting:
        {
            D2D1_RECT_F labelRect = fullRect;
            labelRect.bottom = 170.0f;
            std::wstring ansLabel = I18n::Get(IDS_LABEL_ANSWER);
            m_pRenderTarget->DrawText(ansLabel.c_str(), static_cast<UINT32>(ansLabel.length()), m_pTextFormatLabel, labelRect, m_pBlackBrush);
        }
        break;
        case AppState::History:
        {
            // 1. タイトル描画
            D2D1_RECT_F titleRect = fullRect;
            titleRect.bottom = 100.0f;
            std::wstring histTitle = I18n::Get(IDS_LABEL_HISTORY);
            m_pRenderTarget->DrawText(histTitle.c_str(), static_cast<UINT32>(histTitle.length()), m_pTextFormatTitle, titleRect, m_pBlackBrush);

            if (m_history.empty()) {
                std::wstring emptyText = I18n::Get(IDS_EMPTY_HISTORY);
                D2D1_RECT_F listRect = fullRect;
                listRect.top = 150.0f;
                m_pRenderTarget->DrawText(emptyText.c_str(), static_cast<UINT32>(emptyText.length()), m_pTextFormatLabel, listRect, m_pBlackBrush);
            }
            else {
                // グラフの描画領域（余白を持たせる）
                float graphLeft = 100.0f;
                float graphRight = rtSize.width - 100.0f;
                float graphTop = 130.0f;     // タイトルの下
                float graphBottom = 340.0f;  // ボタンと被らないように上へ持ち上げる (元350.0f)
                float graphWidth = graphRight - graphLeft;
                float graphHeight = graphBottom - graphTop;

                // 2. L字型の軸（X軸・Y軸）を描画
                m_pRenderTarget->DrawLine(D2D1::Point2F(graphLeft, graphTop), D2D1::Point2F(graphLeft, graphBottom), m_pAxisBrush, 2.0f);
                m_pRenderTarget->DrawLine(D2D1::Point2F(graphLeft, graphBottom), D2D1::Point2F(graphRight, graphBottom), m_pAxisBrush, 2.0f);

                // Y軸の100%ライン（点線などの代わりに薄い実線を描画）
                m_pRenderTarget->DrawLine(D2D1::Point2F(graphLeft, graphTop), D2D1::Point2F(graphRight, graphTop), m_pAxisBrush, 0.5f);
                m_pRenderTarget->DrawLine(D2D1::Point2F(graphRight, graphTop), D2D1::Point2F(graphRight, graphBottom), m_pAxisBrush, 0.5f);

                // 3. データの数に合わせて棒グラフの幅と間隔を計算
                int dataCount = static_cast<int>(m_history.size());
                float stepX = graphWidth / dataCount; // 1データあたりの幅
                float barWidth = stepX * 0.6f;        // 棒そのものの太さ（60%を使用して隙間を空ける）

                int index = 0;
                for (const auto& pair : m_history) {
                    const HistoryKey& key = pair.first;
                    const HistoryData& data = pair.second;

                    // 正答率(0.0 ～ 1.0)の計算
                    float rate = (data.total > 0) ? (static_cast<float>(data.correct) / data.total) : 0.0f;

                    // 棒グラフの座標を計算
                    float xCenter = graphLeft + (index * stepX) + (stepX / 2.0f);
                    float barLeft = xCenter - (barWidth / 2.0f);
                    float barRight = xCenter + (barWidth / 2.0f);
                    float barTop = graphBottom - (graphHeight * rate);

                    D2D1_RECT_F barRect = D2D1::RectF(barLeft, barTop, barRight, graphBottom);

                    // 4. 棒の描画
                    m_pRenderTarget->FillRectangle(barRect, m_pBarBrush);

                    // ▼▼ ここを修正 (テキストの位置を調整) ▼▼
                    // 5. 棒の上に正答率(%)を描画 (棒の少し上に配置)
                    std::wstring rateText = std::to_wstring(static_cast<int>(rate * 100)) + L"%";
                    D2D1_RECT_F textRect = D2D1::RectF(barLeft - 30.0f, barTop - 25.0f, barRight + 30.0f, barTop);
                    m_pRenderTarget->DrawText(rateText.c_str(), static_cast<UINT32>(rateText.length()), m_pTextFormatHistory, textRect, m_pBlackBrush);

                    // 6. X軸の下に設定内容のラベルを描画
                    wchar_t labelBuf[64];
                    swprintf_s(labelBuf, 64, L"%d%s\n%.1f%s", key.digits, I18n::Get(IDS_UNIT_DIGIT).c_str(), key.speed, I18n::Get(IDS_UNIT_SEC).c_str());
                    D2D1_RECT_F labelRect = D2D1::RectF(xCenter - 40.0f, graphBottom + 5.0f, xCenter + 40.0f, graphBottom + 50.0f);
                    m_pRenderTarget->DrawText(labelBuf, static_cast<UINT32>(wcslen(labelBuf)), m_pTextFormatHistory, labelRect, m_pBlackBrush);

                    index++;
                }
            }
        }
        break;
        case AppState::Result:
        {
            // 1. 結果のタイトル描画 (正解なら赤、不正解なら青)
            std::wstring resultTitle = m_isCorrect ? I18n::Get(IDS_RESULT_CORRECT) : I18n::Get(IDS_RESULT_WRONG);
            ID2D1SolidColorBrush* titleBrush = m_isCorrect ? m_pRedBrush : m_pBlueBrush;

            D2D1_RECT_F titleRect = fullRect;
            titleRect.bottom = 150.0f; // 画面上部
            m_pRenderTarget->DrawText(resultTitle.c_str(), static_cast<UINT32>(resultTitle.length()), m_pTextFormatTitle, titleRect, titleBrush);

            // 2. 詳細テキストの描画 (ユーザーの解答と実際の正解)
            std::wstring detailText = I18n::Get(IDS_RESULT_YOUR) + std::to_wstring(m_userAnswer) + L"\n" +
                I18n::Get(IDS_RESULT_ANS) + std::to_wstring(m_correctAnswer);

            D2D1_RECT_F detailRect = fullRect;
            detailRect.top = 180.0f;   // タイトルの少し下から
            detailRect.bottom = 350.0f;
            m_pRenderTarget->DrawText(detailText.c_str(), static_cast<UINT32>(detailText.length()), m_pTextFormatLabel, detailRect, m_pBlackBrush);
        }
        break;
        }
        // ▲▲ ここを修正 ▲▲

        HRESULT hr = m_pRenderTarget->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) { DiscardDeviceResources(); }
    }
    // リソース管理 (Create/Discard) やメッセージプロシージャ等は省略
};

// グローバルまたはウィンドウに紐づけたインスタンス
FlashAnzanApp* g_pApp = nullptr;

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_COMMAND:
        if (g_pApp) {
            // ボタンのIDに応じて処理を分岐
            int wmId = LOWORD(wParam);
            if (wmId == 1001) /* スタートボタン */ {
                g_pApp->StartGame();
            }
            else if (wmId == 1002) /* 提出ボタン */ {
                g_pApp->SubmitAnswer();
            }
            else if (wmId == 1003) /* 履歴ボタン */ {
                g_pApp->ChangeState(AppState::History);
            }
            else if (wmId == 1004) /* 戻るボタン */ {
                g_pApp->ChangeState(AppState::Title);
            }
        }
        break;
    case WM_PAINT:
        if (g_pApp) g_pApp->OnRender();
        ValidateRect(hwnd, NULL);
        break;
    case WM_ERASEBKGND:
		return 1;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    default:
        return DefWindowProc(hwnd, message, wParam, lParam);
    }
    return 0;
}

// Windowsアプリケーションのエントリーポイント
int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE hPrevInstance,
    _In_ LPWSTR    lpCmdLine,
    _In_ int       nCmdShow)
{
#ifdef _DEBUG
    // 言語を英語に設定
    //SetThreadUILanguage(MAKELCID(MAKELANGID(LANG_JAPANESE, SUBLANG_JAPANESE_JAPAN), SORT_DEFAULT));
    //SetThreadUILanguage(MAKELCID(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), SORT_DEFAULT));
    //SetThreadUILanguage(MAKELCID(MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL), SORT_DEFAULT));
    //SetThreadUILanguage(MAKELCID(MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED), SORT_DEFAULT));
    //SetThreadUILanguage(MAKELCID(MAKELANGID(LANG_KOREAN, SUBLANG_DEFAULT), SORT_DEFAULT));
    //SetThreadUILanguage(MAKELCID(MAKELANGID(LANG_SPANISH, SUBLANG_DEFAULT), SORT_DEFAULT));
    //SetThreadUILanguage(MAKELCID(MAKELANGID(LANG_RUSSIAN, SUBLANG_DEFAULT), SORT_DEFAULT));
#endif

    I18n::Init(hInstance);
    // 1. ウィンドウクラスの登録
    const wchar_t CLASS_NAME[] = L"FlashAnzanWindowClass";

    WNDCLASS wc = { };
    wc.lpfnWndProc = WndProc;     // メッセージプロシージャの指定
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
	wc.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_ICON1));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);

    RegisterClass(&wc);

    // 2. ウィンドウの作成
    HWND hwnd = CreateWindowEx(
        0,                              // 拡張ウィンドウスタイル
        CLASS_NAME,                     // ウィンドウクラス名
        I18n::Get(IDS_APP_TITLE).c_str(),                // ウィンドウタイトル
        (WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME & ~WS_MAXIMIZEBOX) | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT,   // X, Y座標
        800, 600,                       // 幅, 高さ
        NULL,       // 親ウィンドウ
        NULL,       // メニュー
        hInstance,  // インスタンスハンドル
        NULL        // 追加のアプリケーションデータ
    );

    if (hwnd == NULL) {
        return 0;
    }

    // 3. アプリケーションクラスの生成と初期化
    g_pApp = new FlashAnzanApp();
    if (g_pApp->Initialize(hInstance, hwnd)) {
        // ウィンドウを表示
        ShowWindow(hwnd, nCmdShow);

        // メッセージループの開始
        g_pApp->RunMessageLoop();
    }

    // 終了処理
    delete g_pApp;
    return 0;
}