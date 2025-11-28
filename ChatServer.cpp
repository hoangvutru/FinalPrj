
// ChatServer.cpp : Defines the class behaviors for the application.
//

#include "pch.h"
#include "framework.h"
#include "ChatServer.h"
#include "ChatServerDlg.h"
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

#ifdef _DEBUG
#define new DEBUG_NEW
#endif


// CChatServerApp

BEGIN_MESSAGE_MAP(CChatServerApp, CWinApp)
	ON_COMMAND(ID_HELP, &CWinApp::OnHelp)
END_MESSAGE_MAP()


// CChatServerApp construction

CChatServerApp::CChatServerApp()
{
	// support Restart Manager
	m_dwRestartManagerSupportFlags = AFX_RESTART_MANAGER_SUPPORT_RESTART;
}

CChatServerApp theApp;
#define SERVICE_NAME _T("ChatServerService")
#define SERVICE_DISPLAY_NAME _T("Chat Server Service")
static SERVICE_STATUS        g_ss = {0};
static SERVICE_STATUS_HANDLE g_ssh = NULL;
static HANDLE                g_stop = NULL;
static CChatServerDlg*       g_pService = nullptr; // Changed to pointer

BOOL InstallService();
BOOL UninstallService();
BOOL StartServiceProgrammatic();
BOOL StopServiceProgrammatic();
BOOL StopDependentServices();

VOID WINAPI ServiceCtrlHandler(DWORD ctrl) {
    switch (ctrl)
    {
    case SERVICE_CONTROL_STOP:
        if (g_ss.dwCurrentState == SERVICE_RUNNING) {
            g_ss.dwCurrentState = SERVICE_STOP_PENDING;
            g_ss.dwCheckPoint = 0;
            g_ss.dwWaitHint = 30000;
            SetServiceStatus(g_ssh, &g_ss);
            if (g_stop) SetEvent(g_stop);
        }
        break;
    case SERVICE_CONTROL_INTERROGATE:
        SetServiceStatus(g_ssh, &g_ss);
        break;
    default:
        break;
    }
}

DWORD WINAPI ServiceWorker(LPVOID) {
    if (g_pService) {
        g_pService->ServiceStartCore();
        while (WaitForSingleObject(g_stop, 1000) != WAIT_OBJECT_0) { 
            // Keep service running - update checkpoint periodically
            g_ss.dwCheckPoint++;
            if (g_ss.dwCheckPoint > 1000) g_ss.dwCheckPoint = 0;
            SetServiceStatus(g_ssh, &g_ss);
        }
        g_pService->ServiceStopCore();
    }
    return 0;
}

VOID WINAPI ServiceMain(DWORD, LPTSTR*) {
    CreateDirectory(_T("C:\\ChatServer"), NULL);
    g_pService = new CChatServerDlg();
    
    g_ssh = RegisterServiceCtrlHandler(SERVICE_NAME, ServiceCtrlHandler);
    if (!g_ssh) {
        if (g_pService) {
            delete g_pService;
            g_pService = nullptr;
        }
        return;
    }
    
    // Initialize service status
    g_ss.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_ss.dwCurrentState = SERVICE_START_PENDING;
    g_ss.dwControlsAccepted = SERVICE_ACCEPT_STOP;
    g_ss.dwWin32ExitCode = 0;
    g_ss.dwServiceSpecificExitCode = 0;
    g_ss.dwCheckPoint = 0;
    g_ss.dwWaitHint = 30000; // 30 seconds
    
    SetServiceStatus(g_ssh, &g_ss);
    
    // Create stop event
    g_stop = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (!g_stop) {
        g_ss.dwCurrentState = SERVICE_STOPPED;
        g_ss.dwWin32ExitCode = GetLastError();
        SetServiceStatus(g_ssh, &g_ss);
        if (g_pService) {
            delete g_pService;
            g_pService = nullptr;
        }
        return;
    }
    
    // Start server in worker thread
    HANDLE h = CreateThread(NULL, 0, ServiceWorker, NULL, 0, NULL);
    if (!h) {
        CloseHandle(g_stop);
        g_stop = NULL;
        g_ss.dwCurrentState = SERVICE_STOPPED;
        g_ss.dwWin32ExitCode = GetLastError();
        SetServiceStatus(g_ssh, &g_ss);
        if (g_pService) {
            delete g_pService;
            g_pService = nullptr;
        }
        return;
    }
    
    // Wait a moment for server to start
    Sleep(2000);
    g_ss.dwCurrentState = SERVICE_RUNNING;
    g_ss.dwCheckPoint = 0;
    g_ss.dwWaitHint = 0;
    SetServiceStatus(g_ssh, &g_ss);
    WaitForSingleObject(g_stop, INFINITE);
    if (WaitForSingleObject(h, 30000) != WAIT_OBJECT_0) {
        TerminateThread(h, 0);
    }
    CloseHandle(h);
    CloseHandle(g_stop);
    g_stop = NULL;
    
    // Cleanup
    if (g_pService) {
        delete g_pService;
        g_pService = nullptr;
    }
    
    // Service stopped
    g_ss.dwControlsAccepted = 0;
    g_ss.dwCurrentState = SERVICE_STOPPED;
    g_ss.dwWin32ExitCode = 0;
    g_ss.dwServiceSpecificExitCode = 0;
    SetServiceStatus(g_ssh, &g_ss);
}

BOOL InstallService()
{
    SC_HANDLE hSCManager;
    TCHAR szUnquotedPath[MAX_PATH];
    SC_HANDLE hService;
    
    if (!GetModuleFileName(NULL, szUnquotedPath, MAX_PATH))
    {
        _tprintf(_T("Cannot install service (%d)\n"), GetLastError());
        return FALSE;
    }
    
    TCHAR szPath[MAX_PATH];
    _stprintf_s(szPath, MAX_PATH, _T("\"%s\""), szUnquotedPath);
    
    hSCManager = OpenSCManager(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    if (hSCManager == NULL)
    {
        _tprintf(_T("OpenSCManager failed (%d)\n"), GetLastError());
        return FALSE;
    }
    
    hService = CreateService(
        hSCManager,
        SERVICE_NAME,
        SERVICE_DISPLAY_NAME,
        SERVICE_ALL_ACCESS,
        SERVICE_WIN32_OWN_PROCESS,
        SERVICE_AUTO_START,
        SERVICE_ERROR_NORMAL,
        szPath,
        NULL, NULL, NULL, NULL, NULL);
    
    if (hService == NULL)
    {
        DWORD error = GetLastError();
        if (error == ERROR_SERVICE_EXISTS) {
            _tprintf(_T("Service already exists.\n"));
        } else {
            _tprintf(_T("CreateService failed (%d)\n"), error);
        }
        CloseServiceHandle(hSCManager);
        return FALSE;
    }
    
    _tprintf(_T("Service installed successfully.\n"));
    
    CloseServiceHandle(hService);
    CloseServiceHandle(hSCManager);
    return TRUE;
}

BOOL UninstallService()
{
    SC_HANDLE hSCManager = OpenSCManager(NULL, NULL, SC_MANAGER_CONNECT);
    if (hSCManager == NULL)
    {
        _tprintf(_T("OpenSCManager failed (%d)\n"), GetLastError());
        return FALSE;
    }
    
    SC_HANDLE hService = OpenService(hSCManager, SERVICE_NAME, SERVICE_STOP | DELETE);
    if (hService == NULL)
    {
        DWORD error = GetLastError();
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            _tprintf(_T("Service does not exist.\n"));
        } else {
            _tprintf(_T("OpenService failed (%d)\n"), error);
        }
        CloseServiceHandle(hSCManager);
        return FALSE;
    }

    SERVICE_STATUS status;
    ControlService(hService, SERVICE_CONTROL_STOP, &status);
    Sleep(2000);
    
    BOOL result = DeleteService(hService);
    if (result) {
        _tprintf(_T("Service uninstalled successfully.\n"));
    } else {
        _tprintf(_T("DeleteService failed (%d)\n"), GetLastError());
    }
    
    CloseServiceHandle(hService);
    CloseServiceHandle(hSCManager);
    return result;
}

BOOL StartServiceProgrammatic()
{
    SERVICE_STATUS_PROCESS ssStatus;
    DWORD dwOldCheckPoint;
    DWORD dwStartTickCount;
    DWORD dwWaitTime;
    DWORD dwBytesNeeded;
    
    SC_HANDLE schSCManager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (NULL == schSCManager)
    {
        _tprintf(_T("OpenSCManager failed (%d)\n"), GetLastError());
        return FALSE;
    }
    
    SC_HANDLE schService = OpenService(schSCManager, SERVICE_NAME, SERVICE_ALL_ACCESS);
    if (schService == NULL)
    {
        _tprintf(_T("OpenService failed (%d)\n"), GetLastError());
        CloseServiceHandle(schSCManager);
        return FALSE;
    }
    
    if (!QueryServiceStatusEx(schService, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssStatus,
                              sizeof(SERVICE_STATUS_PROCESS), &dwBytesNeeded))
    {
        _tprintf(_T("QueryServiceStatusEx failed (%d)\n"), GetLastError());
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return FALSE;
    }
    
    if (ssStatus.dwCurrentState != SERVICE_STOPPED && ssStatus.dwCurrentState != SERVICE_STOP_PENDING)
    {
        _tprintf(_T("Service is already running\n"));
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return TRUE;
    }
    
    dwStartTickCount = (DWORD)GetTickCount64();  // Cast ULONGLONG to DWORD (safe for 32-bit DWORD)
    dwOldCheckPoint = ssStatus.dwCheckPoint;
    while (ssStatus.dwCurrentState == SERVICE_STOP_PENDING)
    {
        dwWaitTime = ssStatus.dwWaitHint / 10;
        if (dwWaitTime < 1000) dwWaitTime = 1000;
        else if (dwWaitTime > 10000) dwWaitTime = 10000;
        
        Sleep(dwWaitTime);
        
        if (!QueryServiceStatusEx(schService, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssStatus,
                                  sizeof(SERVICE_STATUS_PROCESS), &dwBytesNeeded))
        {
            _tprintf(_T("QueryServiceStatusEx failed (%d)\n"), GetLastError());
            CloseServiceHandle(schService);
            CloseServiceHandle(schSCManager);
            return FALSE;
        }
        
        if (ssStatus.dwCheckPoint > dwOldCheckPoint)
        {
            dwStartTickCount = (DWORD)GetTickCount64();  // Cast ULONGLONG to DWORD (safe for 32-bit DWORD)
            dwOldCheckPoint = ssStatus.dwCheckPoint;
        }
        else
        {
            if (GetTickCount64() - dwStartTickCount > ssStatus.dwWaitHint)
            {
                _tprintf(_T("Timeout waiting for service to stop\n"));
                CloseServiceHandle(schService);
                CloseServiceHandle(schSCManager);
                return FALSE;
            }
        }
    }
    if (!::StartService(schService, 0, NULL))
    {
        _tprintf(_T("StartService failed (%d)\n"), GetLastError());
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return FALSE;
    }
    
    _tprintf(_T("Service start pending...\n"));
    if (!QueryServiceStatusEx(schService, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssStatus,
                              sizeof(SERVICE_STATUS_PROCESS), &dwBytesNeeded))
    {
        _tprintf(_T("QueryServiceStatusEx failed (%d)\n"), GetLastError());
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return FALSE;
    }
    
    dwStartTickCount = (DWORD)GetTickCount64();  // Cast ULONGLONG to DWORD (safe for 32-bit DWORD)
    dwOldCheckPoint = ssStatus.dwCheckPoint;
    
    while (ssStatus.dwCurrentState == SERVICE_START_PENDING)
    {
        dwWaitTime = ssStatus.dwWaitHint / 10;
        if (dwWaitTime < 1000) dwWaitTime = 1000;
        else if (dwWaitTime > 10000) dwWaitTime = 10000;
        
        Sleep(dwWaitTime);
        
        if (!QueryServiceStatusEx(schService, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssStatus,
                                  sizeof(SERVICE_STATUS_PROCESS), &dwBytesNeeded))
        {
            _tprintf(_T("QueryServiceStatusEx failed (%d)\n"), GetLastError());
            break;
        }
        
        if (ssStatus.dwCheckPoint > dwOldCheckPoint)
        {
            dwStartTickCount = (DWORD)GetTickCount64();  // Cast ULONGLONG to DWORD (safe for 32-bit DWORD)
            dwOldCheckPoint = ssStatus.dwCheckPoint;
        }
        else
        {
            if (GetTickCount64() - dwStartTickCount > ssStatus.dwWaitHint)
            {
                break;
            }
        }
    }
    
    if (ssStatus.dwCurrentState == SERVICE_RUNNING)
    {
        _tprintf(_T("Service started successfully.\n"));
    }
    else
    {
        _tprintf(_T("Service not started. Current State: %d\n"), ssStatus.dwCurrentState);
    }
    
    CloseServiceHandle(schService);
    CloseServiceHandle(schSCManager);
    return ssStatus.dwCurrentState == SERVICE_RUNNING;
}

BOOL StopDependentServices()
{
    DWORD i;
    DWORD dwBytesNeeded;
    DWORD dwCount;
    
    LPENUM_SERVICE_STATUS lpDependencies = NULL;
    ENUM_SERVICE_STATUS ess;
    SC_HANDLE hDepService;
    SERVICE_STATUS_PROCESS ssp;
    
    SC_HANDLE schSCManager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (NULL == schSCManager)
    {
        return FALSE;
    }
    
    SC_HANDLE schService = OpenService(schSCManager, SERVICE_NAME,
                                       SERVICE_STOP | SERVICE_QUERY_STATUS | SERVICE_ENUMERATE_DEPENDENTS);
    if (schService == NULL)
    {
        CloseServiceHandle(schSCManager);
        return FALSE;
    }
    
    DWORD dwStartTime = (DWORD)GetTickCount64();  // Cast ULONGLONG to DWORD (safe for 32-bit DWORD)
    DWORD dwTimeout = 30000; // 30 seconds
    if (EnumDependentServices(schService, SERVICE_ACTIVE, lpDependencies, 0, &dwBytesNeeded, &dwCount))
    {
        // No dependent services
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return TRUE;
    }
    
    if (GetLastError() != ERROR_MORE_DATA)
    {
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return FALSE;
    }
    lpDependencies = (LPENUM_SERVICE_STATUS)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, dwBytesNeeded);
    if (!lpDependencies)
    {
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return FALSE;
    }

    if (!EnumDependentServices(schService, SERVICE_ACTIVE, lpDependencies, dwBytesNeeded,
                               &dwBytesNeeded, &dwCount))
    {
        HeapFree(GetProcessHeap(), 0, lpDependencies);
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return FALSE;
    }

    for (i = 0; i < dwCount; i++)
    {
        ess = *(lpDependencies + i);
        hDepService = OpenService(schSCManager, ess.lpServiceName, SERVICE_STOP | SERVICE_QUERY_STATUS);
        
        if (hDepService)
        {
            if (ControlService(hDepService, SERVICE_CONTROL_STOP, (LPSERVICE_STATUS)&ssp))
            {
                while (ssp.dwCurrentState != SERVICE_STOPPED)
                {
                    Sleep(ssp.dwWaitHint);
                    if (!QueryServiceStatusEx(hDepService, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssp,
                                             sizeof(SERVICE_STATUS_PROCESS), &dwBytesNeeded))
                    {
                        break;
                    }
                    
                    if (ssp.dwCurrentState == SERVICE_STOPPED)
                        break;
                    
                    if (GetTickCount64() - dwStartTime > dwTimeout)
                        break;
                }
            }
            CloseServiceHandle(hDepService);
        }
    }
    
    HeapFree(GetProcessHeap(), 0, lpDependencies);
    CloseServiceHandle(schService);
    CloseServiceHandle(schSCManager);
    return TRUE;
}

BOOL StopServiceProgrammatic()
{
    SERVICE_STATUS_PROCESS ssp;
    DWORD dwStartTime = (DWORD)GetTickCount64();  // Cast ULONGLONG to DWORD (safe for 32-bit DWORD)
    DWORD dwBytesNeeded;
    DWORD dwTimeout = 30000;
    DWORD dwWaitTime;
    
    SC_HANDLE schSCManager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (NULL == schSCManager)
    {
        _tprintf(_T("OpenSCManager failed (%d)\n"), GetLastError());
        return FALSE;
    }
    
    SC_HANDLE schService = OpenService(schSCManager, SERVICE_NAME,
                                       SERVICE_STOP | SERVICE_QUERY_STATUS | SERVICE_ENUMERATE_DEPENDENTS);
    if (schService == NULL)
    {
        _tprintf(_T("OpenService failed (%d)\n"), GetLastError());
        CloseServiceHandle(schSCManager);
        return FALSE;
    }
    
    if (!QueryServiceStatusEx(schService, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssp,
                              sizeof(SERVICE_STATUS_PROCESS), &dwBytesNeeded))
    {
        _tprintf(_T("QueryServiceStatusEx failed (%d)\n"), GetLastError());
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return FALSE;
    }
    
    if (ssp.dwCurrentState == SERVICE_STOPPED)
    {
        _tprintf(_T("Service is already stopped.\n"));
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return TRUE;
    }
    
    while (ssp.dwCurrentState == SERVICE_STOP_PENDING)
    {
        _tprintf(_T("Service stop pending...\n"));
        dwWaitTime = ssp.dwWaitHint / 10;
        if (dwWaitTime < 1000) dwWaitTime = 1000;
        else if (dwWaitTime > 10000) dwWaitTime = 10000;
        
        Sleep(dwWaitTime);
        
        if (!QueryServiceStatusEx(schService, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssp,
                                  sizeof(SERVICE_STATUS_PROCESS), &dwBytesNeeded))
        {
            _tprintf(_T("QueryServiceStatusEx failed (%d)\n"), GetLastError());
            break;
        }
        
        if (ssp.dwCurrentState == SERVICE_STOPPED)
        {
            _tprintf(_T("Service stopped successfully.\n"));
            CloseServiceHandle(schService);
            CloseServiceHandle(schSCManager);
            return TRUE;
        }
        
        if (GetTickCount64() - dwStartTime > dwTimeout)
        {
            _tprintf(_T("Service stop timed out.\n"));
            break;
        }
    }
  
    if (!StopDependentServices())
    {
        _tprintf(_T("StopDependentServices failed\n"));
    }
    
    if (!ControlService(schService, SERVICE_CONTROL_STOP, (LPSERVICE_STATUS)&ssp))
    {
        _tprintf(_T("ControlService failed (%d)\n"), GetLastError());
        CloseServiceHandle(schService);
        CloseServiceHandle(schSCManager);
        return FALSE;
    }

    while (ssp.dwCurrentState != SERVICE_STOPPED)
    {
        Sleep(ssp.dwWaitHint);
        if (!QueryServiceStatusEx(schService, SC_STATUS_PROCESS_INFO, (LPBYTE)&ssp,
                                  sizeof(SERVICE_STATUS_PROCESS), &dwBytesNeeded))
        {
            _tprintf(_T("QueryServiceStatusEx failed (%d)\n"), GetLastError());
            break;
        }
        
        if (ssp.dwCurrentState == SERVICE_STOPPED)
            break;
        
        if (GetTickCount64() - dwStartTime > dwTimeout)
        {
            _tprintf(_T("Wait timed out\n"));
            break;
        }
    }
    
    if (ssp.dwCurrentState == SERVICE_STOPPED)
    {
        _tprintf(_T("Service stopped successfully\n"));
    }
    
    CloseServiceHandle(schService);
    CloseServiceHandle(schSCManager);
    return ssp.dwCurrentState == SERVICE_STOPPED;
}

BOOL CChatServerApp::InitInstance()
{
	CWinApp::InitInstance();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    
    if (argc > 1)
    {
        if (_tcsicmp(argv[1], _T("/install")) == 0 || _tcsicmp(argv[1], _T("-install")) == 0)
        {
            BOOL result = InstallService();
            LocalFree(argv);
            return result;
        }
        else if (_tcsicmp(argv[1], _T("/uninstall")) == 0 || _tcsicmp(argv[1], _T("-uninstall")) == 0)
        {
            BOOL result = UninstallService();
            LocalFree(argv);
            return result;
        }
        else if (_tcsicmp(argv[1], _T("/start")) == 0 || _tcsicmp(argv[1], _T("-start")) == 0)
        {
            BOOL result = StartServiceProgrammatic();
            LocalFree(argv);
            return result;
        }
        else if (_tcsicmp(argv[1], _T("/stop")) == 0 || _tcsicmp(argv[1], _T("-stop")) == 0)
        {
            BOOL result = StopServiceProgrammatic();
            LocalFree(argv);
            return result;
        }
        else
        {
            _tprintf(_T("Usage:\n"));
            _tprintf(_T("  %s /install    - Install service\n"), argv[0]);
            _tprintf(_T("  %s /uninstall  - Uninstall service\n"), argv[0]);
            _tprintf(_T("  %s /start      - Start service\n"), argv[0]);
            _tprintf(_T("  %s /stop       - Stop service\n"), argv[0]);
            _tprintf(_T("  %s             - Run as service\n"), argv[0]);
            LocalFree(argv);
            return FALSE;
        }
    }
    LocalFree(argv);
    SERVICE_TABLE_ENTRY st[] = {
        { (LPTSTR)SERVICE_NAME, ServiceMain },
        { NULL, NULL }
    };
    StartServiceCtrlDispatcher(st);
	return FALSE;
}

