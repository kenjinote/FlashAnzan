#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <vector>
#include <map>
#include <sstream>
#include <cmath>
#include "sqlite3.h"
#include <ctime>
#include <shlobj.h>
#include <filesystem>
#include "resource.h"

#define ID_BTN_START  1001
#define ID_BTN_SUBMIT 1002
#define ID_BTN_HISTORY 1003
#define ID_BTN_BACK   1004

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

enum class AppState {
    Title,
    History,
    Countdown,
    Flashing,
    Blank,
    InputWaiting,
    Result
};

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

struct HistoryData {
    int total = 0;
    int correct = 0;
};

struct I18n {
    static HINSTANCE hInst;

    static void Init(HINSTANCE hInstance) {
        hInst = hInstance;
    }

    static std::wstring Get(UINT id) {
        wchar_t buf[256];
        int len = LoadStringW(hInst, id, buf, 256);
        if (len > 0) return std::wstring(buf, len);
        return L"";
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
    IDWriteTextFormat* m_pTextFormatTitle;
    IDWriteTextFormat* m_pTextFormatLabel;
    IDWriteTextFormat* m_pTextFormatFlash;
    IDWriteTextFormat* m_pTextFormatHistory;
    ID2D1SolidColorBrush* m_pBlackBrush;

    ID2D1SolidColorBrush* m_pButtonBrush = nullptr;
    ID2D1SolidColorBrush* m_pButtonHoverBrush = nullptr;
    ID2D1SolidColorBrush* m_pSelectedBrush = nullptr;
    ID2D1SolidColorBrush* m_pBoxBorderBrush = nullptr;
    ID2D1SolidColorBrush* m_pRedBrush = nullptr;
    ID2D1SolidColorBrush* m_pBlueBrush = nullptr;
    ID2D1SolidColorBrush* m_pBarBrush = nullptr;
    ID2D1SolidColorBrush* m_pAxisBrush = nullptr;
    ID2D1SolidColorBrush* m_pWhiteBrush = nullptr;

    AppState m_state;

    int m_selDigitIndex = 2;
    int m_selCountIndex = 0;
    int m_selSpeedIndex = 1;
    std::wstring m_inputText = L"";

    const int COUNT_VALUES[5] = { 5, 10, 15, 20, 25 };
    const float SPEED_VALUES[5] = { 1.0f, 0.5f, 0.3f, 0.2f, 0.1f };

    int m_currentDigits;
    int m_currentCount;
    float m_currentSpeed;
    std::vector<int> m_numbers;
    int m_correctAnswer;

    int m_flashIndex;
    int m_countdownValue;

    std::map<HistoryKey, HistoryData> m_history;

    int m_userAnswer;
    bool m_isCorrect;

    sqlite3* m_db = nullptr;
    double m_timeAccumulator = 0.0;
    HFONT hFont = NULL;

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
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.2f, 0.6f, 1.0f), &m_pButtonBrush);
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.3f, 0.7f, 1.0f), &m_pButtonHoverBrush);
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(1.0f, 0.6f, 0.2f), &m_pSelectedBrush);
                m_pRenderTarget->CreateSolidColorBrush(D2D1::ColorF(0.5f, 0.5f, 0.5f), &m_pBoxBorderBrush);
            }
        }
    }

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
        if (m_pButtonBrush) { m_pButtonBrush->Release(); m_pButtonBrush = nullptr; }
        if (m_pButtonHoverBrush) { m_pButtonHoverBrush->Release(); m_pButtonHoverBrush = nullptr; }
        if (m_pSelectedBrush) { m_pSelectedBrush->Release(); m_pSelectedBrush = nullptr; }
        if (m_pBoxBorderBrush) { m_pBoxBorderBrush->Release(); m_pBoxBorderBrush = nullptr; }
        if (m_pRenderTarget) { m_pRenderTarget->Release(); m_pRenderTarget = nullptr; }
    }

    bool HitTest(float x, float y, const D2D1_RECT_F& rect) {
        return (x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom);
    }

    void LoadHistoryFromDB() {
        const char* sql = "SELECT Digits, Count, Speed, IsCorrect FROM History;";
        sqlite3_stmt* stmt;

        if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, 0) == SQLITE_OK) {
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                int digits = sqlite3_column_int(stmt, 0);
                int count = sqlite3_column_int(stmt, 1);
                float speed = static_cast<float>(sqlite3_column_double(stmt, 2));
                int isCorrect = sqlite3_column_int(stmt, 3);

                HistoryKey key = { digits, count, speed };
                m_history[key].total++;
                if (isCorrect) {
                    m_history[key].correct++;
                }
            }
            sqlite3_finalize(stmt);
        }
    }

    void SaveHistoryToDB(int digits, int count, float speed, bool isCorrect) {
        if (!m_db) return;

        time_t now = time(0);
        struct tm tstruct;
        localtime_s(&tstruct, &now);
        char timeBuf[80];
        strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", &tstruct);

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

    std::wstring GetDatabasePath() {
        PWSTR path = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &path))) {
            std::filesystem::path dbPath(path);
            CoTaskMemFree(path);

            dbPath /= L"FlashAnzan";

            std::error_code ec;
            std::filesystem::create_directories(dbPath, ec);

            dbPath /= L"flash_anzan_history.db";

            return dbPath.wstring();
        }

        return L"flash_anzan_history.db";
    }

    void UpdateGameLogic(double deltaTime) {
        m_timeAccumulator += deltaTime;

        double blankTime = m_currentSpeed * 0.3;
        if (blankTime > 0.05) blankTime = 0.05;
        double flashTime = m_currentSpeed - blankTime;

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
            m_timeAccumulator -= targetTime;

            if (m_state == AppState::Countdown) {
                m_countdownValue--;
                if (m_countdownValue <= 0) {
                    m_flashIndex = 0;
                    m_timeAccumulator = 0.0;
                    ChangeState(AppState::Flashing);
                }
            }
            else if (m_state == AppState::Flashing) {
                m_state = AppState::Blank;
            }
            else if (m_state == AppState::Blank) {
                m_flashIndex++;
                if (m_flashIndex >= m_currentCount) {
                    ChangeState(AppState::InputWaiting);
                }
                else {
                    m_state = AppState::Flashing;
                }
            }

            InvalidateRect(m_hwnd, NULL, FALSE);
        }
    }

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

        if (count > 0) return;

        sqlite3_exec(m_db, "BEGIN TRANSACTION;", 0, 0, 0);

        const char* insertSql = "INSERT INTO History (PlayDate, Digits, Count, Speed, IsCorrect) VALUES (?, ?, ?, ?, ?);";
        sqlite3_stmt* insertStmt;
        sqlite3_prepare_v2(m_db, insertSql, -1, &insertStmt, 0);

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

        addData("2023-10-01 10:00:00", 2, 10, 1.0f, 20, 0.95);
        addData("2023-10-05 12:30:00", 3, 10, 0.5f, 30, 0.80);
        addData("2023-10-10 15:15:00", 3, 15, 0.3f, 40, 0.65);
        addData("2023-10-15 20:00:00", 4, 10, 0.3f, 25, 0.40);
        addData("2023-10-20 09:45:00", 4, 20, 0.2f, 15, 0.20);
        addData("2023-10-25 18:00:00", 5, 20, 0.1f, 10, 0.10);

        sqlite3_finalize(insertStmt);
        sqlite3_exec(m_db, "COMMIT;", 0, 0, 0);
    }

public:
    FlashAnzanApp() : m_hwnd(NULL), m_pD2DFactory(NULL), m_pRenderTarget(NULL),
        m_pDWriteFactory(NULL), m_pTextFormatTitle(NULL), m_pTextFormatLabel(NULL), m_pTextFormatFlash(NULL), m_pTextFormatHistory(NULL), m_pBlackBrush(NULL),
        m_state(AppState::Title) {}

    ~FlashAnzanApp() {
        if (hFont) DeleteObject(hFont);
        DiscardDeviceResources();
        if (m_db) {
            sqlite3_close(m_db);
        }
        if (m_pDWriteFactory) { m_pDWriteFactory->Release(); m_pDWriteFactory = nullptr; }
        if (m_pD2DFactory) { m_pD2DFactory->Release(); m_pD2DFactory = nullptr; }
    }

    bool Initialize(HINSTANCE hInstance, HWND hwnd) {
        m_hwnd = hwnd;
        srand(static_cast<unsigned int>(time(nullptr)));

        std::wstring dbPath = GetDatabasePath();
        int rc = sqlite3_open16(dbPath.c_str(), &m_db);

        if (rc == SQLITE_OK) {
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
            LoadHistoryFromDB();
        }

        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_pD2DFactory);
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&m_pDWriteFactory));

        m_pDWriteFactory->CreateTextFormat(
            L"メイリオ", NULL, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 40.0f, L"ja-jp", &m_pTextFormatTitle);
        m_pTextFormatTitle->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormatTitle->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        m_pDWriteFactory->CreateTextFormat(
            L"メイリオ", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 24.0f, L"ja-jp", &m_pTextFormatLabel);
        m_pTextFormatLabel->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormatLabel->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        m_pDWriteFactory->CreateTextFormat(
            L"メイリオ", NULL, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 120.0f, L"ja-jp", &m_pTextFormatFlash);
        m_pTextFormatFlash->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormatFlash->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        m_pDWriteFactory->CreateTextFormat(
            L"メイリオ", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 16.0f, L"ja-jp", &m_pTextFormatHistory);
        m_pTextFormatHistory->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormatHistory->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

        ChangeState(AppState::Title);
        return true;
    }

    void RunMessageLoop() {
        MSG msg = {};
        LARGE_INTEGER freq, lastTime, currentTime;

        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&lastTime);

        while (msg.message != WM_QUIT) {
            if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
            else {
                QueryPerformanceCounter(&currentTime);
                double deltaTime = static_cast<double>(currentTime.QuadPart - lastTime.QuadPart) / freq.QuadPart;
                lastTime = currentTime;

                if (m_state == AppState::Countdown || m_state == AppState::Flashing || m_state == AppState::Blank) {
                    UpdateGameLogic(deltaTime);
                }
                else {
                    Sleep(1);
                }
            }
        }
    }

    void ChangeState(AppState newState) {
        m_state = newState;
        if (m_state == AppState::InputWaiting) {
            m_inputText = L"";
        }
        InvalidateRect(m_hwnd, NULL, FALSE);
    }

    void StartGame() {
        m_currentDigits = m_selDigitIndex + 1;
        m_currentCount = COUNT_VALUES[m_selCountIndex];
        m_currentSpeed = SPEED_VALUES[m_selSpeedIndex];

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
        m_timeAccumulator = 0.0;
        ChangeState(AppState::Countdown);
    }

    void SubmitAnswer() {
        if (m_inputText.empty()) return;
        m_userAnswer = _wtoi(m_inputText.c_str());

        HistoryKey key = { m_currentDigits, m_currentCount, m_currentSpeed };
        m_history[key].total++;

        if (m_userAnswer == m_correctAnswer) {
            m_history[key].correct++;
            m_isCorrect = true;
        }
        else {
            m_isCorrect = false;
        }

        SaveHistoryToDB(m_currentDigits, m_currentCount, m_currentSpeed, m_isCorrect);
        ChangeState(AppState::Result);
    }

    void OnLButtonDown(int x, int y) {
        float fx = static_cast<float>(x);
        float fy = static_cast<float>(y);

        if (m_state == AppState::Title) {
            float startX = 150.0f, boxW = 80.0f, boxH = 40.0f, margin = 10.0f;
            for (int i = 0; i < 5; ++i) {
                D2D1_RECT_F rDigit = D2D1::RectF(startX + i * (boxW + margin), 150.0f, startX + i * (boxW + margin) + boxW, 150.0f + boxH);
                D2D1_RECT_F rCount = D2D1::RectF(startX + i * (boxW + margin), 220.0f, startX + i * (boxW + margin) + boxW, 220.0f + boxH);
                D2D1_RECT_F rSpeed = D2D1::RectF(startX + i * (boxW + margin), 290.0f, startX + i * (boxW + margin) + boxW, 290.0f + boxH);

                if (HitTest(fx, fy, rDigit)) m_selDigitIndex = i;
                if (HitTest(fx, fy, rCount)) m_selCountIndex = i;
                if (HitTest(fx, fy, rSpeed)) m_selSpeedIndex = i;
            }

            D2D1_RECT_F rStart = D2D1::RectF(300.0f, 380.0f, 500.0f, 430.0f);
            D2D1_RECT_F rHistory = D2D1::RectF(300.0f, 450.0f, 500.0f, 500.0f);

            if (HitTest(fx, fy, rStart)) StartGame();
            if (HitTest(fx, fy, rHistory)) ChangeState(AppState::History);
        }
        else if (m_state == AppState::InputWaiting) {
            D2D1_RECT_F rSubmit = D2D1::RectF(300.0f, 320.0f, 500.0f, 370.0f);
            if (HitTest(fx, fy, rSubmit)) SubmitAnswer();
        }
        else if (m_state == AppState::History || m_state == AppState::Result) {
            D2D1_RECT_F rBack = D2D1::RectF(300.0f, 480.0f, 500.0f, 530.0f);
            if (HitTest(fx, fy, rBack)) ChangeState(AppState::Title);
        }
        InvalidateRect(m_hwnd, NULL, FALSE);
    }

    void OnChar(wchar_t ch) {
        if (m_state == AppState::InputWaiting) {
            if (ch >= L'0' && ch <= L'9') {
                if (m_inputText.length() < 9) m_inputText += ch;
            }
            else if (ch == VK_BACK && !m_inputText.empty()) {
                m_inputText.pop_back();
            }
            InvalidateRect(m_hwnd, NULL, FALSE);
        }
    }

    void OnRender() {
        CreateDeviceResources();
        m_pRenderTarget->BeginDraw();

        if (m_state == AppState::Countdown || m_state == AppState::Flashing || m_state == AppState::Blank) {
            m_pRenderTarget->Clear(D2D1::ColorF(0.0f, 0.15f, 0.4f));
        }
        else {
            m_pRenderTarget->Clear(D2D1::ColorF(0.5f, 0.65f, 0.85f));
        }

        D2D1_SIZE_F rtSize = m_pRenderTarget->GetSize();
        D2D1_RECT_F fullRect = D2D1::RectF(0, 0, rtSize.width, rtSize.height);

        switch (m_state) {
        case AppState::Title:
        {
            D2D1_RECT_F titleRect = fullRect;
            titleRect.bottom = 120.0f;
            m_pRenderTarget->DrawText(I18n::Get(IDS_APP_TITLE).c_str(), static_cast<UINT32>(I18n::Get(IDS_APP_TITLE).length()), m_pTextFormatTitle, titleRect, m_pBlackBrush);

            auto DrawOptions = [&](float y, const std::wstring& label, int selectedIdx, auto getLabelFunc) {
                D2D1_RECT_F lRect = D2D1::RectF(20.0f, y, 140.0f, y + 40.0f);
                m_pRenderTarget->DrawText(label.c_str(), static_cast<UINT32>(label.length()), m_pTextFormatLabel, lRect, m_pBlackBrush);

                float startX = 150.0f, boxW = 80.0f, boxH = 40.0f, margin = 10.0f;
                for (int i = 0; i < 5; ++i) {
                    D2D1_RECT_F boxRect = D2D1::RectF(startX + i * (boxW + margin), y, startX + i * (boxW + margin) + boxW, y + boxH);
                    if (i == selectedIdx) {
                        m_pRenderTarget->FillRectangle(boxRect, m_pSelectedBrush);
                    }
                    else {
                        m_pRenderTarget->FillRectangle(boxRect, m_pWhiteBrush);
                    }
                    m_pRenderTarget->DrawRectangle(boxRect, m_pBoxBorderBrush, 1.0f);

                    std::wstring text = getLabelFunc(i);
                    m_pRenderTarget->DrawText(text.c_str(), static_cast<UINT32>(text.length()), m_pTextFormatLabel, boxRect, m_pBlackBrush);
                }
                };

            DrawOptions(150.0f, I18n::Get(IDS_LABEL_DIGITS), m_selDigitIndex, [&](int i) { return std::to_wstring(i + 1); });
            DrawOptions(220.0f, I18n::Get(IDS_LABEL_COUNT), m_selCountIndex, [&](int i) { return std::to_wstring(COUNT_VALUES[i]); });
            DrawOptions(290.0f, I18n::Get(IDS_LABEL_SPEED), m_selSpeedIndex, [&](int i) {
                wchar_t buf[32]; swprintf_s(buf, 32, L"%.1f", SPEED_VALUES[i]); return std::wstring(buf);
                });

            D2D1_RECT_F rStart = D2D1::RectF(300.0f, 380.0f, 500.0f, 430.0f);
            m_pRenderTarget->FillRectangle(rStart, m_pButtonBrush);
            m_pRenderTarget->DrawText(I18n::Get(IDS_BTN_START).c_str(), static_cast<UINT32>(I18n::Get(IDS_BTN_START).length()), m_pTextFormatLabel, rStart, m_pWhiteBrush);

            D2D1_RECT_F rHistory = D2D1::RectF(300.0f, 450.0f, 500.0f, 500.0f);
            m_pRenderTarget->FillRectangle(rHistory, m_pButtonBrush);
            m_pRenderTarget->DrawText(I18n::Get(IDS_BTN_HISTORY).c_str(), static_cast<UINT32>(I18n::Get(IDS_BTN_HISTORY).length()), m_pTextFormatLabel, rHistory, m_pWhiteBrush);
        }
        break;
        case AppState::Countdown:
        {
            std::wstring text = std::to_wstring(m_countdownValue);
            m_pRenderTarget->DrawText(text.c_str(), 1, m_pTextFormatFlash, fullRect, m_pWhiteBrush);
        }
        break;
        case AppState::Flashing:
        {
            std::wstring text = std::to_wstring(m_numbers[m_flashIndex]);
            m_pRenderTarget->DrawText(text.c_str(), static_cast<UINT32>(text.length()), m_pTextFormatFlash, fullRect, m_pWhiteBrush);
        }
        break;
        case AppState::Blank:
        {
        }
        break;
        case AppState::InputWaiting:
        {
            D2D1_RECT_F labelRect = fullRect;
            labelRect.bottom = 170.0f;
            m_pRenderTarget->DrawText(I18n::Get(IDS_LABEL_ANSWER).c_str(), static_cast<UINT32>(I18n::Get(IDS_LABEL_ANSWER).length()), m_pTextFormatLabel, labelRect, m_pBlackBrush);

            D2D1_RECT_F inputRect = D2D1::RectF(250.0f, 220.0f, 550.0f, 280.0f);
            m_pRenderTarget->FillRectangle(inputRect, m_pWhiteBrush);
            m_pRenderTarget->DrawRectangle(inputRect, m_pBoxBorderBrush, 2.0f);

            std::wstring dispText = m_inputText + L"_";
            m_pRenderTarget->DrawText(dispText.c_str(), static_cast<UINT32>(dispText.length()), m_pTextFormatTitle, inputRect, m_pBlackBrush);

            D2D1_RECT_F rSubmit = D2D1::RectF(300.0f, 320.0f, 500.0f, 370.0f);
            m_pRenderTarget->FillRectangle(rSubmit, m_pButtonBrush);
            m_pRenderTarget->DrawText(I18n::Get(IDS_BTN_SUBMIT).c_str(), static_cast<UINT32>(I18n::Get(IDS_BTN_SUBMIT).length()), m_pTextFormatLabel, rSubmit, m_pWhiteBrush);
        }
        break;
        case AppState::History:
        {
            D2D1_RECT_F titleRect = fullRect;
            titleRect.bottom = 100.0f;
            m_pRenderTarget->DrawText(I18n::Get(IDS_LABEL_HISTORY).c_str(), static_cast<UINT32>(I18n::Get(IDS_LABEL_HISTORY).length()), m_pTextFormatTitle, titleRect, m_pBlackBrush);

            if (m_history.empty()) {
                std::wstring emptyText = I18n::Get(IDS_EMPTY_HISTORY);
                D2D1_RECT_F listRect = fullRect;
                listRect.top = 150.0f;
                m_pRenderTarget->DrawText(emptyText.c_str(), static_cast<UINT32>(emptyText.length()), m_pTextFormatLabel, listRect, m_pBlackBrush);
            }
            else {
                float graphLeft = 100.0f;
                float graphRight = rtSize.width - 100.0f;
                float graphTop = 130.0f;
                float graphBottom = 340.0f;
                float graphWidth = graphRight - graphLeft;
                float graphHeight = graphBottom - graphTop;

                m_pRenderTarget->DrawLine(D2D1::Point2F(graphLeft, graphTop), D2D1::Point2F(graphLeft, graphBottom), m_pAxisBrush, 2.0f);
                m_pRenderTarget->DrawLine(D2D1::Point2F(graphLeft, graphBottom), D2D1::Point2F(graphRight, graphBottom), m_pAxisBrush, 2.0f);

                m_pRenderTarget->DrawLine(D2D1::Point2F(graphLeft, graphTop), D2D1::Point2F(graphRight, graphTop), m_pAxisBrush, 0.5f);
                m_pRenderTarget->DrawLine(D2D1::Point2F(graphRight, graphTop), D2D1::Point2F(graphRight, graphBottom), m_pAxisBrush, 0.5f);

                int dataCount = static_cast<int>(m_history.size());
                float stepX = graphWidth / dataCount;
                float barWidth = stepX * 0.6f;

                int index = 0;
                for (const auto& pair : m_history) {
                    const HistoryKey& key = pair.first;
                    const HistoryData& data = pair.second;

                    float rate = (data.total > 0) ? (static_cast<float>(data.correct) / data.total) : 0.0f;

                    float xCenter = graphLeft + (index * stepX) + (stepX / 2.0f);
                    float barLeft = xCenter - (barWidth / 2.0f);
                    float barRight = xCenter + (barWidth / 2.0f);
                    float barTop = graphBottom - (graphHeight * rate);

                    D2D1_RECT_F barRect = D2D1::RectF(barLeft, barTop, barRight, graphBottom);
                    m_pRenderTarget->FillRectangle(barRect, m_pBarBrush);

                    std::wstring rateText = std::to_wstring(static_cast<int>(rate * 100)) + L"%";
                    D2D1_RECT_F textRect = D2D1::RectF(barLeft - 30.0f, barTop - 25.0f, barRight + 30.0f, barTop);
                    m_pRenderTarget->DrawText(rateText.c_str(), static_cast<UINT32>(rateText.length()), m_pTextFormatHistory, textRect, m_pBlackBrush);

                    wchar_t labelBuf[64];
                    swprintf_s(labelBuf, 64, L"%d%s\n%.1f%s", key.digits, I18n::Get(IDS_UNIT_DIGIT).c_str(), key.speed, I18n::Get(IDS_UNIT_SEC).c_str());
                    D2D1_RECT_F labelRect = D2D1::RectF(xCenter - 40.0f, graphBottom + 5.0f, xCenter + 40.0f, graphBottom + 50.0f);
                    m_pRenderTarget->DrawText(labelBuf, static_cast<UINT32>(wcslen(labelBuf)), m_pTextFormatHistory, labelRect, m_pBlackBrush);

                    index++;
                }
            }

            D2D1_RECT_F rBack = D2D1::RectF(300.0f, 480.0f, 500.0f, 530.0f);
            m_pRenderTarget->FillRectangle(rBack, m_pButtonBrush);
            m_pRenderTarget->DrawText(I18n::Get(IDS_BTN_BACK).c_str(), static_cast<UINT32>(I18n::Get(IDS_BTN_BACK).length()), m_pTextFormatLabel, rBack, m_pWhiteBrush);
        }
        break;
        case AppState::Result:
        {
            std::wstring resultTitle = m_isCorrect ? I18n::Get(IDS_RESULT_CORRECT) : I18n::Get(IDS_RESULT_WRONG);
            ID2D1SolidColorBrush* titleBrush = m_isCorrect ? m_pRedBrush : m_pBlueBrush;

            D2D1_RECT_F titleRect = fullRect;
            titleRect.bottom = 150.0f;
            m_pRenderTarget->DrawText(resultTitle.c_str(), static_cast<UINT32>(resultTitle.length()), m_pTextFormatTitle, titleRect, titleBrush);

            std::wstring detailText = I18n::Get(IDS_RESULT_YOUR) + std::to_wstring(m_userAnswer) + L"\n" +
                I18n::Get(IDS_RESULT_ANS) + std::to_wstring(m_correctAnswer);

            D2D1_RECT_F detailRect = fullRect;
            detailRect.top = 180.0f;
            detailRect.bottom = 350.0f;
            m_pRenderTarget->DrawText(detailText.c_str(), static_cast<UINT32>(detailText.length()), m_pTextFormatLabel, detailRect, m_pBlackBrush);

            D2D1_RECT_F rBack = D2D1::RectF(300.0f, 480.0f, 500.0f, 530.0f);
            m_pRenderTarget->FillRectangle(rBack, m_pButtonBrush);
            m_pRenderTarget->DrawText(I18n::Get(IDS_BTN_BACK).c_str(), static_cast<UINT32>(I18n::Get(IDS_BTN_BACK).length()), m_pTextFormatLabel, rBack, m_pWhiteBrush);
        }
        break;
        }

        HRESULT hr = m_pRenderTarget->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) { DiscardDeviceResources(); }
    }
};

FlashAnzanApp* g_pApp = nullptr;

LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_LBUTTONDOWN:
        if (g_pApp) g_pApp->OnLButtonDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        break;
    case WM_CHAR:
        if (g_pApp) g_pApp->OnChar(static_cast<wchar_t>(wParam));
        break;
    case WM_KEYDOWN:
        if (wParam == VK_RETURN && g_pApp) {
            g_pApp->SubmitAnswer();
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

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE hPrevInstance,
    _In_ LPWSTR    lpCmdLine,
    _In_ int       nCmdShow)
{
    I18n::Init(hInstance);
    const wchar_t CLASS_NAME[] = L"FlashAnzanWindowClass";

    WNDCLASS wc = { };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = CLASS_NAME;
    wc.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_ICON1));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);

    RegisterClass(&wc);

    HWND hwnd = CreateWindowEx(
        0,
        CLASS_NAME,
        I18n::Get(IDS_APP_TITLE).c_str(),
        (WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME & ~WS_MAXIMIZEBOX) | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT,
        800, 600,
        NULL,
        NULL,
        hInstance,
        NULL
    );

    if (hwnd == NULL) {
        return 0;
    }

    g_pApp = new FlashAnzanApp();
    if (g_pApp->Initialize(hInstance, hwnd)) {
        ShowWindow(hwnd, nCmdShow);
        g_pApp->RunMessageLoop();
    }

    delete g_pApp;
    return 0;
}