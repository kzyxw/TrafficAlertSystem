#include "../Protocol.h"
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <tchar.h>
#include <windows.h>

#define TAM 200
#define PAR_NOME _T("NPIPE")

//<----------> Inicio das funÃ§Ãµes de manipulaÃ§Ã£o do registry <---------->
//
// FunÃ§Ã£o para criar o valor do parametro NPIPE no registry, retornando 0 se
// sucesso e -1 se falha
int criarValor(HKEY chaveReg, const TCHAR *nomePar, const TCHAR *valorPar) {
  LSTATUS res =
      RegSetValueEx(chaveReg, // Handle da chave (HKEY)
                    nomePar,  // Nome do valor (TCHAR*)
                    0,        // Reservado (sempre 0)
                    REG_SZ,   // Tipo do valor (REG_SZ para string)
                    (const BYTE *)valorPar, // O valor a ser escrito (TCHAR*)
                    (DWORD)((_tcslen(valorPar) + 1) *
                            sizeof(TCHAR)) // Tamanho do valor em bytes
      );
  if (res == ERROR_SUCCESS) {
    _tprintf(_T("[OK] Valor do parÃ¢metro '%s' definido para: %s\n"), nomePar,
             valorPar);
    return 0; // Sucesso
  } else {
    _tprintf(_T("[ERRO] Falha ao definir o valor. CÃ³digo: %d\n"), res);
    return -1; // Falha na definiÃ§Ã£o
  }
}

// FunÃ§Ã£o para obter o valor do parametro NPIPE no registry, retornando 0 se
// sucesso e -1 se falha
int obterValor(HKEY chaveReg, const TCHAR *nomePar, TCHAR *valorPar) {
  DWORD tipo; // O Windows vai escrever aqui se Ã© REG_SZ, REG_DWORD, etc.
  DWORD tamanho =
      TAM; // IMPORTANTE: Inicializar com o tamanho mÃ¡ximo do teu buffer
  ZeroMemory(valorPar, TAM * sizeof(TCHAR));
  LSTATUS res =
      RegQueryValueEx(chaveReg, // Handle da chave (HKEY)
                      nomePar,  // Nome do valor (TCHAR*)
                      NULL,     // Reservado (sempre NULL)
                      &tipo,    // ENDEREÃ‡O da variÃ¡vel para receber o tipo (nÃ£o
                      // passar REG_SZ aqui!)
                      (LPBYTE)valorPar, // O buffer onde o texto serÃ¡ guardado
                      &tamanho          // ENDEREÃ‡O da variÃ¡vel com o tamanho
      );
  if (res == ERROR_SUCCESS) {
    if (tipo == REG_SZ) {
      _tprintf(_T("[OK] Valor do parÃ¢metro '%s': %s\n"), nomePar, valorPar);
      return 0; // Sucesso
    } else {
      _tprintf(_T("[ERRO] O parÃ¢metro '%s' nÃ£o Ã© do tipo string.\n"), nomePar);
      return -1; // Tipo incorreto
    }
  } else {
    _tprintf(_T("[ERRO] O nome do 'NPIPE' nÃ£o foi especificado (args ou ")
             _T("registry)!. CÃ³digo: %d\n"),
             res);
    return -1; // Falha na consulta
  }
}

// FunÃ§Ã£o para criar/abrir a chave do registry, retornando 0 se sucesso e -1 se
// falha
int criarChave(HKEY *chaveReg, const TCHAR *caminhoReg) {
  LSTATUS status;
  DWORD dwDisposition;
  status = RegCreateKeyEx(HKEY_CURRENT_USER, caminhoReg, 0, NULL,
                          REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL,
                          chaveReg, &dwDisposition);
  if (status == ERROR_SUCCESS) {
    if (dwDisposition == REG_CREATED_NEW_KEY) {
      // _tprintf(_T("[INFO] Chave criada: %s\n"), caminhoReg);
    } else {
      _tprintf(_T("[INFO] Chave aberta: %s\n"), caminhoReg);
    }
  } else {
    _tprintf(_T("[ERRO] Erro %d ao aceder ao registo.\n"), status);
  }
  return status;
}
//
//<----------> Fim das funÃ§Ãµes de manipulaÃ§Ã£o do registry <---------->

//<---------->Inicio das funÃ§Ãµes das threads  <---------->
//

DWORD WINAPI threadLerCmd(LPVOID dados) {
  HANDLE hPipe = (HANDLE)dados;
  TCHAR cmd[TAM];
  BOOL fim = FALSE;
  int id = -1;
  while (!fim) {
    _tscanf_s(_T("%s"), cmd, TAM);
    _tprintf(_T("Comando lido: %s\n"), cmd);

    if (_tcscmp(cmd, _T("desligar")) == 0) {

      MSG_CMD msgDesligar;
      msgDesligar.tipo = MSG_DESLIGAR;
      DWORD bytesEscritos;

      OVERLAPPED ovWrite;
      ZeroMemory(&ovWrite, sizeof(OVERLAPPED));
      ovWrite.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);

      WriteFile(hPipe, &msgDesligar, sizeof(MSG_CMD), &bytesEscritos, &ovWrite);
      GetOverlappedResult(hPipe, &ovWrite, &bytesEscritos, TRUE); // O TRUE obriga a esperar que a escrita termine!
      CloseHandle(ovWrite.hEvent);

      // Ponto 6: Esperar confirmaÃ§Ã£o! 
      // NOTA: Como a threadAlertas jÃ¡ estÃ¡ sempre a fazer ReadFile, nÃ£o podemos fazer outro ReadFile aqui (senÃ£o entram em conflito e geram "lixo").
      // Vamos deixar a threadAlertas apanhar a resposta e fechar o programa!
      _tprintf(_T("A aguardar confirmação da Central...\n"));
      Sleep(INFINITE);

    } else if (_tcscmp(cmd, _T("ligar")) == 0) {
      _tprintf(_T("Placar encontra-se atualmente ligado Ã  Central!\n"));
    } else {
      _tprintf(_T("Comando desconhecido. Use 'desligar'.\n"));
    }
  }

  return 0;
}

DWORD WINAPI threadAlertas(LPVOID dados) {
  HANDLE hPipe = (HANDLE)dados;

  HANDLE hTimer = CreateWaitableTimer(NULL, FALSE, NULL);
  HANDLE hEventoPipe = CreateEvent(NULL, TRUE, FALSE, NULL);

  OVERLAPPED ovRead;
  ZeroMemory(&ovRead, sizeof(OVERLAPPED));
  ovRead.hEvent = hEventoPipe;

  HANDLE handles[2] = {hEventoPipe, hTimer};
  BOOL tem_alerta = FALSE;
  MSG_ALERTA alerta;

  // Iniciar a primeira "pesca" (leitura assÃ­ncrona)
  DWORD bytesLidos;
  ReadFile(hPipe, &alerta, sizeof(MSG_ALERTA), &bytesLidos, &ovRead);

  while (TRUE) {
    // Fica a dormir atÃ© que a Central mande mensagem (OBJECT_0) ou o Timer
    // apite (OBJECT_1)
    DWORD waitRes = WaitForMultipleObjects(2, handles, FALSE, INFINITE);

    if (waitRes == WAIT_OBJECT_0) {
      // ====== MENSAGEM DA CENTRAL CHEGOU ======
      DWORD transferidos;
      GetOverlappedResult(hPipe, &ovRead, &transferidos, FALSE);

      if (alerta.tipo == MSG_NOVO_ALERTA) {
        // Obter a hora atual do sistema
        SYSTEMTIME st;
        GetLocalTime(&st);
        _tprintf(_T("\n%02d/%02d/%04d (%02d:%02d:%02d): '%s'\n> "),
                 st.wDay, st.wMonth, st.wYear,
                 st.wHour, st.wMinute, st.wSecond,
                 alerta.msg);

        // Ponto 8: Enviar confirmaÃ§Ã£o de receÃ§Ã£o (eco) de volta para a Central
        DWORD esc;
        OVERLAPPED ovw;
        ZeroMemory(&ovw, sizeof(OVERLAPPED));
        ovw.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        WriteFile(hPipe, &alerta, sizeof(MSG_ALERTA), &esc, &ovw);
        GetOverlappedResult(hPipe, &ovw, &esc, TRUE);
        CloseHandle(ovw.hEvent);

        // Iniciar o cronÃ³metro!
        LARGE_INTEGER li;
        li.QuadPart = -(LONGLONG)alerta.duracao * 10000000LL;
        SetWaitableTimer(hTimer, &li, 0, NULL, NULL, FALSE);
        tem_alerta = TRUE;
      } else if (alerta.tipo == MSG_CANCELAR_ALERTA) {
        // Hora do cancelamento
        SYSTEMTIME st;
        GetLocalTime(&st);
        _tprintf(_T("\n%02d/%02d/%04d (%02d:%02d:%02d): '---'\n> "),
                 st.wDay, st.wMonth, st.wYear,
                 st.wHour, st.wMinute, st.wSecond);

        // Ponto 9: Enviar confirmaÃ§Ã£o de cancelamento (eco) de volta para a Central
        DWORD esc;
        OVERLAPPED ovw;
        ZeroMemory(&ovw, sizeof(OVERLAPPED));
        ovw.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        WriteFile(hPipe, &alerta, sizeof(MSG_ALERTA), &esc, &ovw);
        GetOverlappedResult(hPipe, &ovw, &esc, TRUE);
        CloseHandle(ovw.hEvent);

        CancelWaitableTimer(hTimer);
        tem_alerta = FALSE;
      } else if (alerta.tipo == MSG_ENCERRAR) {
        _tprintf(_T("\n>>> A CENTRAL ORDENOU O ENCERRAMENTO! <<<\n"));
        ExitProcess(0);
      } else if (alerta.tipo == MSG_DESLIGAR) {
        _tprintf(_T("\n>>> CONFIRMAÇÃO DE DESLIGAR RECEBIDA DA CENTRAL! A ENCERRAR... <<<\n"));
        ExitProcess(0);
      }

      // Preparar a rede para pescar a prÃ³xima mensagem
      ResetEvent(hEventoPipe);
      ReadFile(hPipe, &alerta, sizeof(MSG_ALERTA), &bytesLidos, &ovRead);
    } else if (waitRes == WAIT_OBJECT_0 + 1) {
      // ====== O TIMER DO ALERTA ESGOTOU ======
      if (tem_alerta) {
        // Hora do fim do alerta (o '---' que o enunciado pede)
        SYSTEMTIME st;
        GetLocalTime(&st);
        _tprintf(_T("\n%02d/%02d/%04d (%02d:%02d:%02d): '---'\n> "),
                 st.wDay, st.wMonth, st.wYear,
                 st.wHour, st.wMinute, st.wSecond);

        MSG_CMD msgFim;
        msgFim.tipo = MSG_FIM_ALERTA;
        DWORD escritos;

        // Como o Tubo Ã© Overlapped, a escrita tambÃ©m tem de usar um evento prÃ³prio
        OVERLAPPED ovWrite;
        ZeroMemory(&ovWrite, sizeof(OVERLAPPED));
        ovWrite.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
        WriteFile(hPipe, &msgFim, sizeof(MSG_CMD), &escritos, &ovWrite);
        GetOverlappedResult(hPipe, &ovWrite, &escritos, TRUE);
        CloseHandle(ovWrite.hEvent);

        tem_alerta = FALSE;
      }
    }
  }
  return 0;
}

//<----------> Fim das funÃ§Ãµes das threads  <---------->

// <----------> FunÃ§Ã£o que liga Ã  Central <---------->
// Tenta ligar Ã  Central, faz o registo, guarda o ID recebido e devolve o HANDLE
// do pipe
HANDLE LigarACentral(const TCHAR *nomePipe, DWORD *meuId) {
  HANDLE hPipe;
  TCHAR nomeCompletoPipe[TAM];

  // Formatar o nome do pipe
  _stprintf_s(nomeCompletoPipe, TAM, _T("\\\\.\\pipe\\%s"), nomePipe);
  _tprintf(_T("A tentar ligar Ã  Central...\n"));
  while (1) {
    hPipe = CreateFile(nomeCompletoPipe, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (hPipe != INVALID_HANDLE_VALUE) {
      break; // Ligou com sucesso!
    }
    if (GetLastError() != ERROR_PIPE_BUSY) {
      Sleep(2000); // Central ainda nÃ£o estÃ¡ a correr
    } else {
      WaitNamedPipe(nomeCompletoPipe,
                    2000); // Pipe ocupado, espera que fique livre
    }
  }
  // 2. Apresentar-se Ã  Central (Enviar MSG_LIGAR)
  MSG_CMD msgLigar;
  msgLigar.tipo = MSG_LIGAR;
  DWORD bytesEscritos;
  WriteFile(hPipe, &msgLigar, sizeof(MSG_CMD), &bytesEscritos, NULL);
  // 3. Receber o CartÃ£o de CidadÃ£o (Ler MSG_ID)
  MSG_ID msgId;
  DWORD bytesLidos;
  ReadFile(hPipe, &msgId, sizeof(MSG_ID), &bytesLidos, NULL);

  if (msgId.tipo == MSG_ATRIBUIR_ID) {
    // Guarda o ID que a Central enviou na variÃ¡vel que passÃ¡mos por ponteiro
    *meuId = msgId.identificador;
  }
  return hPipe;
}

// <----------> Fim da funÃ§Ã£o que liga Ã  Central <---------->

//<----------> Main <---------->
//
int _tmain(int argc, TCHAR *argv[]) {
  // VariÃ¡veis para manipulaÃ§Ã£o do registry
  HKEY chaveReg;
  TCHAR caminhoReg[TAM], par_valor[TAM]; //-->nome do pipe
  LSTATUS status;
  DWORD dwDisposition;

  // Variaveis para manipulaÃ§Ã£o de threads
  HANDLE th[2];
  DWORD tid[2];

#ifdef UNICODE
  _setmode(_fileno(stdin), _O_WTEXT);
  _setmode(_fileno(stdout), _O_WTEXT);
#endif
  // Construir o caminho do registro
  _stprintf_s(caminhoReg, TAM, _T("%s"), _T("Software\\TrabSO2\\"));

  // Criar ou abrir a chave do registry
  criarChave(&chaveReg, caminhoReg);

  // Verificar se nao passou parametro do nome do pipe
  if (argc <= 1) {
    // Nao passou parametro do nome do pipe, entao obter o valor do registry
    if (obterValor(chaveReg, PAR_NOME, par_valor) == -1) {
      // encerrar o programa!
      RegCloseKey(chaveReg);
      return 1;
    }
  }
  // Passou parametro do nome do pipe
  else {
    // Copia o argumento com seguranÃ§a
    _tcscpy_s(par_valor, TAM, argv[1]);

    // Criar o valor do registry com o nome do pipe
    if (criarValor(chaveReg, PAR_NOME, par_valor) == -1) {
      // Falha ao criar valor
      _tprintf(_T("Falha ao criar o valor para o parÃ¢metro '%s'.\n"), PAR_NOME);
      // encerrar o programa!
      RegCloseKey(chaveReg);
      return 1;
    }
  }

  // Apresentar o nome do pipe
  _tprintf(_T("NamedPipe = '%s'\n"), par_valor); //-->nome do pipe

  // Ponto 5: Esperar comando ligar do utilizador antes de conectar
  TCHAR cmdLig[TAM];
  _tprintf(_T("\nPlacar desligado. Escreva 'ligar' para arrancar:\n> "));
  do {
    _tscanf_s(_T("%s"), cmdLig, TAM);
    if (_tcscmp(cmdLig, _T("sair")) == 0) {
      ExitProcess(0);
    } else if (_tcscmp(cmdLig, _T("ligar")) != 0) {
      _tprintf(_T("Comando desconhecido. Escreva 'ligar' para iniciar.\n> "));
    }
  } while (_tcscmp(cmdLig, _T("ligar")) != 0);

  // Ligar Ã  Central e obter o ID
  DWORD meuID = 0;
  HANDLE hPipeCentral = LigarACentral(par_valor, &meuID);

  _tprintf(_T("Ligado com sucesso! O meu ID de Placar Ã©: %d\n"), meuID);

  // Criar as threads
  th[0] = CreateThread(NULL, 0, threadLerCmd, (LPVOID)hPipeCentral, 0, &tid[0]);
  th[1] =
      CreateThread(NULL, 0, threadAlertas, (LPVOID)hPipeCentral, 0, &tid[1]);

  // Esperar as threads terminarem
  WaitForMultipleObjects(2, th, FALSE, INFINITE);

  CloseHandle(th[0]);
  CloseHandle(th[1]);
  RegCloseKey(chaveReg);

  return 0;
}
//
//<----------> Fim da Main <---------->

