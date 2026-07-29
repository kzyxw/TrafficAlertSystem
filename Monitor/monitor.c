#include <windows.h>
#include <tchar.h>
#include <stdio.h>
#include "../Protocol.h"
#include "resource.h"

#define MAX_PLACAR 20

// Variáveis Globais de Configuração
int maxAlertasPagina = 5;
TCHAR shmNome[256] = _T("ShmPlataforma");
TCHAR syncNome[256] = _T("SyncPlataforma");
int paginaAtual = 0;

// Cópia local dos dados para o Paint (num cenário real, atualizado via thread/sincronização)
SHM_ALERTA dadosAtivos;

// Variáveis Globais de Sincronização e SHM
HANDLE hMutexSync = NULL;
HANDLE hEventSync = NULL;
HANDLE hMapFile = NULL;
SHM_ALERTA* pBufShm = NULL;
HANDLE hThreadListener = NULL;
HANDLE hExitEvent = NULL;
HWND hMainWnd = NULL; // Para fechar a janela principal a partir da thread
BOOL recursosLigados = FALSE; // Indica se estamos ligados à Central

// Protótipos das funções de ligação
void DesconectarRecursos();
BOOL ConectarRecursos();
DWORD WINAPI ThreadMonitorListener(LPVOID lpParam);

LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK ConfigDlgProc(HWND, UINT, WPARAM, LPARAM);

void DesconectarRecursos() {
    if (hThreadListener != NULL) {
        if (hExitEvent != NULL) {
            SetEvent(hExitEvent);
        }
        WaitForSingleObject(hThreadListener, 1000); // Espera até 1s
        CloseHandle(hThreadListener);
        hThreadListener = NULL;
    }

    if (hExitEvent != NULL) {
        CloseHandle(hExitEvent);
        hExitEvent = NULL;
    }

    if (pBufShm != NULL) {
        UnmapViewOfFile(pBufShm);
        pBufShm = NULL;
    }

    if (hMapFile != NULL) {
        CloseHandle(hMapFile);
        hMapFile = NULL;
    }

    if (hEventSync != NULL) {
        CloseHandle(hEventSync);
        hEventSync = NULL;
    }

    if (hMutexSync != NULL) {
        CloseHandle(hMutexSync);
        hMutexSync = NULL;
    }

    recursosLigados = FALSE;
}

BOOL ConectarRecursos() {
    DesconectarRecursos();

    // Abrir Mutex de Sincronização
    TCHAR mutexName[300];
    _stprintf_s(mutexName, 300, _T("%sMutex"), syncNome);
    hMutexSync = OpenMutex(MUTEX_ALL_ACCESS, FALSE, mutexName);
    if (hMutexSync == NULL) {
        return FALSE;
    }

    // Abrir Evento de Sincronização
    TCHAR eventName[300];
    _stprintf_s(eventName, 300, _T("%sEvent"), syncNome);
    hEventSync = OpenEvent(EVENT_ALL_ACCESS, FALSE, eventName);
    if (hEventSync == NULL) {
        CloseHandle(hMutexSync);
        hMutexSync = NULL;
        return FALSE;
    }

    // Abrir SHM (File Mapping)
    hMapFile = OpenFileMapping(FILE_MAP_ALL_ACCESS, FALSE, shmNome);
    if (hMapFile == NULL) {
        CloseHandle(hEventSync);
        CloseHandle(hMutexSync);
        hEventSync = NULL;
        hMutexSync = NULL;
        return FALSE;
    }

    // Mapear vista
    pBufShm = (SHM_ALERTA*)MapViewOfFile(hMapFile, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SHM_ALERTA));
    if (pBufShm == NULL) {
        CloseHandle(hMapFile);
        CloseHandle(hEventSync);
        CloseHandle(hMutexSync);
        hMapFile = NULL;
        hEventSync = NULL;
        hMutexSync = NULL;
        return FALSE;
    }

    // Criar evento de saída para a thread
    hExitEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (hExitEvent == NULL) {
        UnmapViewOfFile(pBufShm);
        CloseHandle(hMapFile);
        CloseHandle(hEventSync);
        CloseHandle(hMutexSync);
        pBufShm = NULL;
        hMapFile = NULL;
        hEventSync = NULL;
        hMutexSync = NULL;
        return FALSE;
    }

    // Iniciar a thread de escuta
    hThreadListener = CreateThread(NULL, 0, ThreadMonitorListener, NULL, 0, NULL);
    if (hThreadListener == NULL) {
        CloseHandle(hExitEvent);
        UnmapViewOfFile(pBufShm);
        CloseHandle(hMapFile);
        CloseHandle(hEventSync);
        CloseHandle(hMutexSync);
        hExitEvent = NULL;
        pBufShm = NULL;
        hMapFile = NULL;
        hEventSync = NULL;
        hMutexSync = NULL;
        return FALSE;
    }

    // Ler os dados iniciais sob proteção do Mutex
    WaitForSingleObject(hMutexSync, INFINITE);
    CopyMemory(&dadosAtivos, pBufShm, sizeof(SHM_ALERTA));
    ReleaseMutex(hMutexSync);

    recursosLigados = TRUE;
    return TRUE;
}

DWORD WINAPI ThreadMonitorListener(LPVOID lpParam) {
    HANDLE handles[2] = { hExitEvent, hEventSync };
    while (TRUE) {
        DWORD dwWait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
        if (dwWait == WAIT_OBJECT_0) {
            // Sinal de saída
            break;
        }
        else if (dwWait == WAIT_OBJECT_0 + 1) {
            // Mudança na SHM detetada!
            BOOL fecharJanela = FALSE;
            if (hMutexSync != NULL) {
                WaitForSingleObject(hMutexSync, INFINITE);
                if (pBufShm != NULL) {
                    CopyMemory(&dadosAtivos, pBufShm, sizeof(SHM_ALERTA));
                    if (dadosAtivos.desligar) {
                        fecharJanela = TRUE;
                    }
                }
                ReleaseMutex(hMutexSync);
            }
            if (fecharJanela) {
                PostMessage(hMainWnd, WM_CLOSE, 0, 0);
                break;
            }
            else {
                // Forçar redesenho da janela
                InvalidateRect(hMainWnd, NULL, TRUE);
            }
        }
        else {
            break;
        }
    }
    return 0;
}

int APIENTRY _tWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPTSTR lpCmdLine, int nCmdShow) {
    WNDCLASSEX wcex;
    HWND hWnd;
    MSG msg;

    ZeroMemory(&dadosAtivos, sizeof(SHM_ALERTA));

    wcex.cbSize = sizeof(WNDCLASSEX);
    wcex.style = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc = WndProc;
    wcex.cbClsExtra = 0;
    wcex.cbWndExtra = 0;
    wcex.hInstance = hInstance;
    wcex.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wcex.hCursor = LoadCursor(NULL, IDC_ARROW);
    wcex.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    // Associa o menu criado no resource.rc
    wcex.lpszMenuName = MAKEINTRESOURCE(IDR_MENU1);
    wcex.lpszClassName = _T("MonitorClass");
    wcex.hIconSm = LoadIcon(NULL, IDI_APPLICATION);

    if (!RegisterClassEx(&wcex)) return -1;

    hWnd = CreateWindow(_T("MonitorClass"), _T("Monitor de Alertas"), WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, NULL, NULL, hInstance, NULL);

    if (!hWnd) return FALSE;

    hMainWnd = hWnd;
    ConectarRecursos(); // Estabelece a ligação inicial com a Central

    ShowWindow(hWnd, nCmdShow);
    UpdateWindow(hWnd);

    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    DesconectarRecursos(); // Desconecta todos os recursos antes de fechar
    return (int)msg.wParam;
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    PAINTSTRUCT ps;
    HDC hdc;
    int alertasAtivosCount = 0;

    switch (message) {
    case WM_COMMAND: {
        int wmId = LOWORD(wParam);
        switch (wmId) {
        case ID_FICHEIRO_CONFIGURACAO:
            // Abre a DialogBox de configuração 
            DialogBox(GetModuleHandle(NULL), MAKEINTRESOURCE(IDD_CONFIG_BOX), hWnd, ConfigDlgProc);
            InvalidateRect(hWnd, NULL, TRUE); // Força redesenho caso o limite de paginação mude
            break;
        case ID_FICHEIRO_ACERCA:
            // Mostra a MessageBox com os autores reais
            MessageBox(hWnd, _T("Monitor de Alertas de Transito\n\nAutores:\nTiago Oliveira - Numero 2023129464\nJose Moreira - Numero 2022132718"), _T("Acerca"), MB_OK | MB_ICONINFORMATION);
            break;
        case ID_FICHEIRO_SAIR:
            // Termina a aplicação eliminando recursos 
            DestroyWindow(hWnd);
            break;
        default:
            return DefWindowProc(hWnd, message, wParam, lParam);
        }
    }
                   break;

    case WM_KEYDOWN: {
        int count = 0;
        for (int i = 0; i < MAX_PLACAR; i++) {
            if (dadosAtivos.placar[i].identificador != 0) {
                count++;
            }
        }
        int maxPaginas = (count + maxAlertasPagina - 1) / maxAlertasPagina;
        if (wParam == VK_NEXT) { // Page Down
            if (paginaAtual < maxPaginas - 1) {
                paginaAtual++;
                InvalidateRect(hWnd, NULL, TRUE);
            }
        }
        else if (wParam == VK_PRIOR) { // Page Up
            if (paginaAtual > 0) {
                paginaAtual--;
                InvalidateRect(hWnd, NULL, TRUE);
            }
        }
        break;
    }

    case WM_PAINT: {
        hdc = BeginPaint(hWnd, &ps);

        // Obter dimensões da área de cliente
        RECT rect;
        GetClientRect(hWnd, &rect);
        int width = rect.right - rect.left;
        int height = rect.bottom - rect.top;

        // Double Buffering (evita cintilação)
        HDC memDC = CreateCompatibleDC(hdc);
        HBITMAP memBitmap = CreateCompatibleBitmap(hdc, width, height);
        SelectObject(memDC, memBitmap);

        // 1. Desenhar Fundo Premium (Dark theme: RGB(18, 22, 28))
        HBRUSH hBGBrush = CreateSolidBrush(RGB(18, 22, 28));
        FillRect(memDC, &rect, hBGBrush);
        DeleteObject(hBGBrush);

        // Criar fontes customizadas elegantes
        HFONT hTitleFont = CreateFont(28, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_OUTLINE_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, VARIABLE_PITCH, _T("Segoe UI"));
        HFONT hHeaderFont = CreateFont(20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_OUTLINE_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, VARIABLE_PITCH, _T("Segoe UI"));
        HFONT hCardFont = CreateFont(16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_OUTLINE_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, VARIABLE_PITCH, _T("Segoe UI"));
        HFONT hSubFont = CreateFont(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_OUTLINE_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, VARIABLE_PITCH, _T("Segoe UI"));

        // 2. Título do Cabeçalho e Estado
        SelectObject(memDC, hTitleFont);
        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, RGB(255, 255, 255));
        TextOut(memDC, 25, 20, _T("Painel de Alertas de Transito"), 30);

        // Estado da Ligação
        SelectObject(memDC, hSubFont);
        if (recursosLigados) {
            SetTextColor(memDC, RGB(46, 204, 113)); // Verde vibrante
            TCHAR statusBuf[300];
            _stprintf_s(statusBuf, 300, _T("Ligado � Central (SHM: %s | Sync: %s)"), shmNome, syncNome);
            TextOut(memDC, 25, 55, statusBuf, (int)_tcslen(statusBuf));
        } else {
            SetTextColor(memDC, RGB(231, 76, 60)); // Vermelho vibrante
            TextOut(memDC, 25, 55, _T("A aguardar liga�ao a Central..."), 31);
        }

        // Desenhar uma linha divisória discreta
        HPEN hDividerPen = CreatePen(PS_SOLID, 1, RGB(40, 50, 65));
        SelectObject(memDC, hDividerPen);
        MoveToEx(memDC, 25, 80, NULL);
        LineTo(memDC, width - 25, 80);
        DeleteObject(hDividerPen);

        // 3. Contar e filtrar alertas ativos
        int alertas[MAX_PLACAR];
        alertasAtivosCount = 0;
        for (int i = 0; i < MAX_PLACAR; i++) {
            if (dadosAtivos.placar[i].identificador != 0) {
                alertas[alertasAtivosCount++] = i;
            }
        }

        int maxPaginas = (alertasAtivosCount + maxAlertasPagina - 1) / maxAlertasPagina;
        if (maxPaginas > 0 && paginaAtual >= maxPaginas) {
            paginaAtual = maxPaginas - 1;
        }

        if (alertasAtivosCount > 0) {
            int yPos = 100;
            int startIndex = paginaAtual * maxAlertasPagina;
            int endIndex = startIndex + maxAlertasPagina;

            for (int i = startIndex; i < endIndex && i < alertasAtivosCount; i++) {
                int idx = alertas[i];

                // Desenhar o Card do Alerta
                RECT cardRect;
                cardRect.left = 25;
                cardRect.right = width - 25;
                cardRect.top = yPos;
                cardRect.bottom = yPos + 65;

                // Fundo do card (RGB(30, 37, 48))
                HBRUSH hCardBrush = CreateSolidBrush(RGB(30, 37, 48));
                FillRect(memDC, &cardRect, hCardBrush);
                DeleteObject(hCardBrush);

                // Desenhar uma borda fina no card (RGB(60, 75, 95))
                HPEN hCardPen = CreatePen(PS_SOLID, 1, RGB(60, 75, 95));
                HPEN oldPen = (HPEN)SelectObject(memDC, hCardPen);
                MoveToEx(memDC, cardRect.left, cardRect.top, NULL);
                LineTo(memDC, cardRect.right, cardRect.top);
                LineTo(memDC, cardRect.right, cardRect.bottom);
                LineTo(memDC, cardRect.left, cardRect.bottom);
                LineTo(memDC, cardRect.left, cardRect.top);
                SelectObject(memDC, oldPen);
                DeleteObject(hCardPen);

                // Texto do Card: ID do Placar (RGB(241, 196, 15)) - Amarelo Gold
                SelectObject(memDC, hHeaderFont);
                SetTextColor(memDC, RGB(241, 196, 15));
                TCHAR idBuf[50];
                _stprintf_s(idBuf, 50, _T("PLACAR #%02d"), dadosAtivos.placar[idx].identificador);
                TextOut(memDC, 45, yPos + 10, idBuf, (int)_tcslen(idBuf));

                // Texto do Card: Mensagem de Alerta (Branco)
                SelectObject(memDC, hCardFont);
                SetTextColor(memDC, RGB(255, 255, 255));
                TextOut(memDC, 45, yPos + 35, dadosAtivos.placar[idx].msg, (int)_tcslen(dadosAtivos.placar[idx].msg));

                // Texto do Card: Duração (RGB(235, 94, 85)) - Vermelho Suave/Laranja
                SelectObject(memDC, hHeaderFont);
                SetTextColor(memDC, RGB(235, 94, 85));
                TCHAR durBuf[50];
                _stprintf_s(durBuf, 50, _T("%d seg"), dadosAtivos.placar[idx].duracao);
                
                // Desenhar alinhado à direita no card
                SIZE sizeDur;
                GetTextExtentPoint32(memDC, durBuf, (int)_tcslen(durBuf), &sizeDur);
                TextOut(memDC, width - 45 - sizeDur.cx, yPos + 18, durBuf, (int)_tcslen(durBuf));

                yPos += 78;
            }
        }
        else {
            // Nenhum alerta ativo
            RECT cardRect;
            cardRect.left = 25;
            cardRect.right = width - 25;
            cardRect.top = 100;
            cardRect.bottom = 220;

            // Borda tracejada/fina para destacar a falta de alertas
            HBRUSH hCardBrush = CreateSolidBrush(RGB(22, 27, 35));
            FillRect(memDC, &cardRect, hCardBrush);
            DeleteObject(hCardBrush);

            HPEN hNoAlertPen = CreatePen(PS_DOT, 1, RGB(80, 95, 110));
            HPEN oldPen = (HPEN)SelectObject(memDC, hNoAlertPen);
            MoveToEx(memDC, cardRect.left, cardRect.top, NULL);
            LineTo(memDC, cardRect.right, cardRect.top);
            LineTo(memDC, cardRect.right, cardRect.bottom);
            LineTo(memDC, cardRect.left, cardRect.bottom);
            LineTo(memDC, cardRect.left, cardRect.top);
            SelectObject(memDC, oldPen);
            DeleteObject(hNoAlertPen);

            SelectObject(memDC, hCardFont);
            SetTextColor(memDC, RGB(140, 150, 165));
            TCHAR noAlertBuf[100] = _T("Não existem alertas de transito ativos neste momento.");
            SIZE sizeNoAlert;
            GetTextExtentPoint32(memDC, noAlertBuf, (int)_tcslen(noAlertBuf), &sizeNoAlert);
            TextOut(memDC, (width - sizeNoAlert.cx) / 2, 145, noAlertBuf, (int)_tcslen(noAlertBuf));
        }

        // 4. Desenhar o Rodapé com Info de Página
        SelectObject(memDC, hSubFont);
        SetTextColor(memDC, RGB(110, 120, 135));
        
        TCHAR pageBuf[100];
        _stprintf_s(pageBuf, 100, _T("Pagina %d de %d  |  Total: %d alerta(s)"), paginaAtual + 1, maxPaginas == 0 ? 1 : maxPaginas, alertasAtivosCount);
        TextOut(memDC, 25, height - 35, pageBuf, (int)_tcslen(pageBuf));

        TCHAR hintBuf[100] = _T("[Page Up / Page Down] para navegar pelas paginas");
        SIZE sizeHint;
        GetTextExtentPoint32(memDC, hintBuf, (int)_tcslen(hintBuf), &sizeHint);
        TextOut(memDC, width - 25 - sizeHint.cx, height - 35, hintBuf, (int)_tcslen(hintBuf));

        // Copiar o buffer completo na tela
        BitBlt(hdc, 0, 0, width, height, memDC, 0, 0, SRCCOPY);

        // Cleanup
        DeleteObject(hTitleFont);
        DeleteObject(hHeaderFont);
        DeleteObject(hCardFont);
        DeleteObject(hSubFont);
        DeleteObject(memBitmap);
        DeleteDC(memDC);

        EndPaint(hWnd, &ps);
    }
    break;

    case WM_DESTROY:
        PostQuitMessage(0);
        break;

    default:
        return DefWindowProc(hWnd, message, wParam, lParam);
    }
    return 0;
}

// Lida com os eventos da DialogBox de Configuração 
INT_PTR CALLBACK ConfigDlgProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam) {
    UNREFERENCED_PARAMETER(lParam);
    switch (message) {
    case WM_INITDIALOG:
        SetDlgItemInt(hDlg, IDC_MAX_ALERTAS, maxAlertasPagina, FALSE);
        SetDlgItemText(hDlg, IDC_SHM_NAME, shmNome);
        SetDlgItemText(hDlg, IDC_SYNC_NAME, syncNome);
        return (INT_PTR)TRUE;

    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK) {
            BOOL bSuccess;
            int tempMax = GetDlgItemInt(hDlg, IDC_MAX_ALERTAS, &bSuccess, FALSE);
            if (bSuccess && tempMax > 0) {
                maxAlertasPagina = tempMax;
            }
            GetDlgItemText(hDlg, IDC_SHM_NAME, shmNome, 256);
            GetDlgItemText(hDlg, IDC_SYNC_NAME, syncNome, 256);

            // Tentar reconectar aos novos recursos reconfigurados
            ConectarRecursos();

            EndDialog(hDlg, LOWORD(wParam));
            return (INT_PTR)TRUE;
        }
        else if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, LOWORD(wParam));
            return (INT_PTR)TRUE;
        }
        break;
    }
    return (INT_PTR)FALSE;
}
