#include "pch.h"
#include "framework.h"
#include "Chat_App.h"
#include "Chat_AppDlg.h"
#include "afxdialogex.h"
#include "CLoginDlg.h"
#include <CommCtrl.h>
#include <RichEdit.h>
#include <wincrypt.h>
#pragma comment(lib, "advapi32.lib")

#define AES_KEY_LENGTH 32

#ifndef BUFFER_SIZE
#define BUFFER_SIZE 2048
#endif

CChatAppDlg::CChatAppDlg(CWnd* pParent) : CDialogEx(IDD_MAIN_CHAT_DIALOG, pParent)
{
    HINSTANCE hInst = ::GetModuleHandle(NULL);
    m_hIcon = (HICON)::LoadImage(hInst, MAKEINTRESOURCE(IDR_MAINFRAME), IMAGE_ICON, 0, 0, LR_DEFAULTCOLOR);
    m_hTreeGroups = NULL;
    m_hListUsers = NULL;
    m_hRichEditChat = NULL;
    m_hEditMessage = NULL;
    m_hBtnSend = NULL;
    m_hStaticChatTitle = NULL;
    lstrcpy(m_currentChatUser, _T(""));
    lstrcpy(m_myUsername, _T(""));
    lstrcpy(m_myPassword, _T(""));
    m_currentSelectedGroup = -1;
    
    m_tcpSocket = INVALID_SOCKET;
    m_hNetworkThread = NULL;
    m_bNetworkRunning = FALSE;
    m_bConnectedToServer = FALSE;
    InitializeCriticalSection(&m_csNetwork);
    m_bLoginSent = FALSE;
    
    memset(m_sessionKey, 0, sizeof(m_sessionKey));
    m_bKeyExchanged = false;
    
    m_hEnv = SQL_NULL_HANDLE;
    m_hDbc = SQL_NULL_HANDLE;
    m_bDatabaseConnected = false;
}

void CChatAppDlg::DoDataExchange(CDataExchange* pDX)
{
    CDialogEx::DoDataExchange(pDX);
}

BEGIN_MESSAGE_MAP(CChatAppDlg, CDialogEx)
    ON_WM_PAINT()
    ON_WM_QUERYDRAGICON()
    ON_WM_DESTROY()
    ON_BN_CLICKED(IDC_BTN_SEND, &CChatAppDlg::OnBnClickedBtnSend)
    ON_WM_TIMER()
    ON_NOTIFY(LVN_ITEMCHANGED, IDC_LIST_USERS, &CChatAppDlg::OnLvnItemchangedListUsers)
END_MESSAGE_MAP()

BOOL CChatAppDlg::OnInitDialog()
{
    CDialogEx::OnInitDialog();

    ASSERT((IDM_ABOUTBOX & 0xFFF0) == IDM_ABOUTBOX);
    ASSERT(IDM_ABOUTBOX < 0xF000);
    HMENU hSysMenu = ::GetSystemMenu(m_hWnd, FALSE);
    if (hSysMenu != NULL)
    {
        TCHAR strAboutMenu[256];
        HINSTANCE hInst = (HINSTANCE)::GetWindowLongPtr(m_hWnd, GWLP_HINSTANCE);
        if (::LoadString(hInst, IDS_ABOUTBOX, strAboutMenu, 256) > 0)
        {
            if (lstrlen(strAboutMenu) > 0)
            {
                ::AppendMenu(hSysMenu, MF_SEPARATOR, 0, NULL);
                ::AppendMenu(hSysMenu, MF_STRING, IDM_ABOUTBOX, strAboutMenu);
            }
        }
    }

    ::SendMessage(m_hWnd, WM_SETICON, ICON_BIG, (LPARAM)m_hIcon);
    ::SendMessage(m_hWnd, WM_SETICON, ICON_SMALL, (LPARAM)m_hIcon);
    
    if (lstrlen(m_myUsername) == 0)
    {
        lstrcpy(m_myUsername, _T("Guest"));
    }

    TCHAR title[256];
    _sntprintf_s(title, 256, _TRUNCATE, _T("Chat Client - %s"), m_myUsername);
    ::SetWindowText(m_hWnd, title);
    InitializeControls();
    
    if (InitDatabaseConnection()) {
        LoadUsersFromDatabase();
    }
    
    CreateSampleData();
    PopulateTreeView();
    
    if (!IsAutorunEnabled()) {
        AddToAutorun();
    }
    
    InitWinsock();
    if (!ConnectToServer("127.0.0.1")) {
        ::MessageBox(m_hWnd, 
            _T("Cannot connect to server!\nPlease make sure the server is running on port 8036."), 
            _T("Connection Error"), MB_OK | MB_ICONWARNING);
    }
    SetTimer(1, 1000, NULL);
    return TRUE;
}
void CChatAppDlg::InitializeControls()
{
    m_hTreeGroups = ::GetDlgItem(m_hWnd, IDC_TREE_GROUPS);
    m_hListUsers = ::GetDlgItem(m_hWnd, IDC_LIST_USERS);
    m_hRichEditChat = ::GetDlgItem(m_hWnd, IDC_RICHEDIT_CHAT);
    m_hEditMessage = ::GetDlgItem(m_hWnd, IDC_EDIT_MESSAGE);
    m_hBtnSend = ::GetDlgItem(m_hWnd, IDC_BTN_SEND);
    m_hStaticChatTitle = ::GetDlgItem(m_hWnd, IDC_STATIC_CHAT_TITLE);

    LONG style = ::GetWindowLong(m_hTreeGroups, GWL_STYLE);
    ::SetWindowLong(m_hTreeGroups, GWL_STYLE, style | TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS);

    ListView_SetExtendedListViewStyle(m_hListUsers, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    LVCOLUMN lvc = { 0 };
    lvc.mask = LVCF_TEXT | LVCF_SUBITEM | LVCF_WIDTH;

    lvc.iSubItem = 0;
    lvc.pszText = _T("Username");
    lvc.cx = 150;
    ListView_InsertColumn(m_hListUsers, 0, &lvc);

    lvc.iSubItem = 1;
    lvc.pszText = _T("Status");
    lvc.cx = 80;
    ListView_InsertColumn(m_hListUsers, 1, &lvc);

    CHARFORMAT2W cf;
    ZeroMemory(&cf, sizeof(CHARFORMAT2W));
    cf.cbSize = sizeof(CHARFORMAT2W);
    cf.dwMask = CFM_FACE;
    wcscpy_s(cf.szFaceName, LF_FACESIZE, L"Segoe UI Emoji");
    ::SendMessageW(m_hRichEditChat, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
    
    ::SendMessageW(m_hRichEditChat, EM_SETREADONLY, TRUE, 0);
}

HTREEITEM CChatAppDlg::InsertTreeItem(LPCTSTR text, HTREEITEM hParent)
{
    TVINSERTSTRUCT tvis = { 0 };
    tvis.hParent = hParent;
    tvis.hInsertAfter = TVI_LAST;
    tvis.item.mask = TVIF_TEXT;
    tvis.item.pszText = (LPTSTR)text;

    return TreeView_InsertItem(m_hTreeGroups, &tvis);
}
LRESULT CChatAppDlg::WindowProc(UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NOTIFY) {
        LPNMHDR pNMHDR = (LPNMHDR)lParam;
        if (pNMHDR->idFrom == IDC_TREE_GROUPS && pNMHDR->code == TVN_SELCHANGED) {
            HandleTreeViewSelection(); return 0;
        }
        if (pNMHDR->idFrom == IDC_LIST_USERS && pNMHDR->code == LVN_ITEMCHANGED) {
            HandleListViewSelection(); return 0;
        }
    }
    return CDialogEx::WindowProc(message, wParam, lParam);
}

void CChatAppDlg::CreateSampleData()
{
    m_groups.clear(); 
    
    GroupInfo grp; 
    lstrcpy(grp.groupName, _T("Online Users"));
    m_groups.push_back(grp);

    GroupInfo grpOffline;
    lstrcpy(grpOffline.groupName, _T("Offline Users"));
    m_groups.push_back(grpOffline);
}

void CChatAppDlg::PopulateTreeView()
{
    TreeView_DeleteAllItems(m_hTreeGroups);
    HTREEITEM hRoot = InsertTreeItem(_T("Users"), TVI_ROOT);
    for (size_t i = 0; i < m_groups.size(); i++) {
        m_groups[i].hTreeItem = InsertTreeItem(m_groups[i].groupName, hRoot);
    }
    TreeView_Expand(m_hTreeGroups, hRoot, TVE_EXPAND);
    if (m_groups.size() > 0) {
        TreeView_SelectItem(m_hTreeGroups, m_groups[0].hTreeItem);
        m_currentSelectedGroup = 0;
        PopulateListView(0);
        TCHAR title[256]; _sntprintf_s(title, 256, _TRUNCATE, _T("Group: %s"), m_groups[0].groupName);
        ::SetWindowText(m_hStaticChatTitle, title);
    }
}

void CChatAppDlg::PopulateListView(int groupIndex)
{
    ListView_DeleteAllItems(m_hListUsers);
    if (groupIndex < 0 || groupIndex >= (int)m_groups.size()) return;

    int itemIndex = 0;
    for (size_t i = 0; i < m_users.size(); i++) {
        if (m_users[i].groupIndex == groupIndex) {
            LVITEM lvi = { 0 };
            lvi.mask = LVIF_TEXT;
            lvi.iItem = itemIndex;
            lvi.iSubItem = 0;
            lvi.pszText = m_users[i].username;
            ListView_InsertItem(m_hListUsers, &lvi);
            ListView_SetItemText(m_hListUsers, itemIndex, 1, m_users[i].status);
            itemIndex++;
        }
    }
}

void CChatAppDlg::HandleTreeViewSelection()
{
    HTREEITEM hSelected = TreeView_GetSelection(m_hTreeGroups);
    if (hSelected == NULL) return;

    for (size_t i = 0; i < m_groups.size(); i++) {
        if (m_groups[i].hTreeItem == hSelected) {
            m_currentSelectedGroup = (int)i;
            PopulateListView(m_currentSelectedGroup);
            TCHAR title[256]; _sntprintf_s(title, 256, _TRUNCATE, _T("Group: %s"), m_groups[i].groupName);
            ::SetWindowText(m_hStaticChatTitle, title);
            ::SetWindowText(m_hRichEditChat, _T("")); lstrcpy(m_currentChatUser, _T(""));
            break;
        }
    }
}

void CChatAppDlg::HandleListViewSelection()
{
    int selectedIndex = ListView_GetNextItem(m_hListUsers, -1, LVNI_SELECTED);
    if (selectedIndex == -1) return;

    TCHAR username[128]; ListView_GetItemText(m_hListUsers, selectedIndex, 0, username, 128);
    lstrcpy(m_currentChatUser, username);
    TCHAR title[256]; _sntprintf_s(title, 256, _TRUNCATE, _T("Chatting with: %s"), username);
    ::SetWindowText(m_hStaticChatTitle, title);
    LoadChatHistory(username);
}

void CChatAppDlg::OnLvnItemchangedListUsers(NMHDR* pNMHDR, LRESULT* pResult)
{
    UNREFERENCED_PARAMETER(pNMHDR);
    HandleListViewSelection();
    if (pResult) {
        *pResult = 0;
    }
}

void CChatAppDlg::LoadChatHistory(LPCTSTR username)
{
    ::SetWindowText(m_hRichEditChat, _T(""));
    
    TCHAR normalizedMyUsername[256] = { 0 };
    TCHAR normalizedOtherUsername[256] = { 0 };
    _tcscpy_s(normalizedMyUsername, 256, m_myUsername);
    _tcscpy_s(normalizedOtherUsername, 256, username);
    
    size_t lenMy = _tcslen(normalizedMyUsername);
    while (lenMy > 0 && normalizedMyUsername[lenMy - 1] == _T(' ')) {
        normalizedMyUsername[--lenMy] = _T('\0');
    }
    for (size_t i = 0; i < lenMy; i++) {
        normalizedMyUsername[i] = (TCHAR)_totlower(normalizedMyUsername[i]);
    }
    
    size_t lenOther = _tcslen(normalizedOtherUsername);
    while (lenOther > 0 && normalizedOtherUsername[lenOther - 1] == _T(' ')) {
        normalizedOtherUsername[--lenOther] = _T('\0');
    }
    for (size_t i = 0; i < lenOther; i++) {
        normalizedOtherUsername[i] = (TCHAR)_totlower(normalizedOtherUsername[i]);
    }
    
    TCHAR filePath[MAX_PATH];
    TCHAR exePath[MAX_PATH];
    GetModuleFileName(NULL, exePath, MAX_PATH);
    TCHAR* pLastSlash = _tcsrchr(exePath, _T('\\'));
    if (pLastSlash) {
        *(pLastSlash + 1) = _T('\0');
    }
    _stprintf_s(filePath, MAX_PATH, _T("%schat_%s_%s.txt"), exePath, normalizedMyUsername, normalizedOtherUsername);
    
    HANDLE hFile = CreateFile(filePath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize > 0 && fileSize < 1024 * 1024) {
            char* buffer = new char[fileSize + 1];
            DWORD bytesRead = 0;
            if (ReadFile(hFile, buffer, fileSize, &bytesRead, NULL)) {
                buffer[bytesRead] = '\0';
                
                char* lineStart = buffer;
                while (*lineStart) {
                    char* lineEnd = strstr(lineStart, "\r\n");
                    if (!lineEnd) lineEnd = lineStart + strlen(lineStart);
                    
                    int lineLen = (int)(lineEnd - lineStart);
                    if (lineLen > 0) {
                        char line[2048];
                        strncpy_s(line, lineStart, lineLen);
                        line[lineLen] = '\0';
                        
#ifdef _UNICODE
                        TCHAR tline[2048];
                        MultiByteToWideChar(CP_UTF8, 0, line, -1, tline, 2048);
                        int textLen = ::GetWindowTextLength(m_hRichEditChat);
                        ::SendMessage(m_hRichEditChat, EM_SETSEL, textLen, textLen);
                        ::SendMessage(m_hRichEditChat, EM_REPLACESEL, FALSE, (LPARAM)tline);
                        ::SendMessage(m_hRichEditChat, EM_REPLACESEL, FALSE, (LPARAM)_T("\r\n"));
#else
                        int textLen = ::GetWindowTextLength(m_hRichEditChat);
                        ::SendMessage(m_hRichEditChat, EM_SETSEL, textLen, textLen);
                        ::SendMessage(m_hRichEditChat, EM_REPLACESEL, FALSE, (LPARAM)line);
                        ::SendMessage(m_hRichEditChat, EM_REPLACESEL, FALSE, (LPARAM)"\r\n");
#endif
                    }
                    
                    if (*lineEnd == '\r') lineEnd += 2;
                    else if (*lineEnd) lineEnd++;
                    else break;
                    lineStart = lineEnd;
                }
                
                ::SendMessage(m_hRichEditChat, WM_VSCROLL, SB_BOTTOM, 0);
            }
            delete[] buffer;
        }
        CloseHandle(hFile);
    }
}

void CChatAppDlg::SaveChatHistory(LPCTSTR username, const ChatMessage& msg)
{
    TCHAR normalizedMyUsername[256] = { 0 };
    TCHAR normalizedOtherUsername[256] = { 0 };
    _tcscpy_s(normalizedMyUsername, 256, m_myUsername);
    _tcscpy_s(normalizedOtherUsername, 256, username);
    
    size_t lenMy = _tcslen(normalizedMyUsername);
    while (lenMy > 0 && normalizedMyUsername[lenMy - 1] == _T(' ')) {
        normalizedMyUsername[--lenMy] = _T('\0');
    }
    for (size_t i = 0; i < lenMy; i++) {
        normalizedMyUsername[i] = (TCHAR)_totlower(normalizedMyUsername[i]);
    }
    
    size_t lenOther = _tcslen(normalizedOtherUsername);
    while (lenOther > 0 && normalizedOtherUsername[lenOther - 1] == _T(' ')) {
        normalizedOtherUsername[--lenOther] = _T('\0');
    }
    for (size_t i = 0; i < lenOther; i++) {
        normalizedOtherUsername[i] = (TCHAR)_totlower(normalizedOtherUsername[i]);
    }
    
    TCHAR filePath[MAX_PATH];
    TCHAR exePath[MAX_PATH];
    GetModuleFileName(NULL, exePath, MAX_PATH);
    TCHAR* pLastSlash = _tcsrchr(exePath, _T('\\'));
    if (pLastSlash) {
        *(pLastSlash + 1) = _T('\0');
    }
    _stprintf_s(filePath, MAX_PATH, _T("%schat_%s_%s.txt"), exePath, normalizedMyUsername, normalizedOtherUsername);
    
    TCHAR formattedMsg[2048];
    if (msg.isMine) {
        _stprintf_s(formattedMsg, 2048, _T("[%s] %s: %s"), msg.timestamp, _T("You"), msg.message);
    } else {
        _stprintf_s(formattedMsg, 2048, _T("[%s] %s: %s"), msg.timestamp, msg.sender, msg.message);
    }
    
    HANDLE hFile = CreateFile(filePath, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE) {
#ifdef _UNICODE
        char ansiMsg[2048];
        WideCharToMultiByte(CP_UTF8, 0, formattedMsg, -1, ansiMsg, 2048, NULL, NULL);
        DWORD bytesWritten = 0;
        WriteFile(hFile, ansiMsg, (DWORD)strlen(ansiMsg), &bytesWritten, NULL);
        WriteFile(hFile, "\r\n", 2, &bytesWritten, NULL);
#else
        DWORD bytesWritten = 0;
        WriteFile(hFile, formattedMsg, (DWORD)strlen(formattedMsg), &bytesWritten, NULL);
        WriteFile(hFile, "\r\n", 2, &bytesWritten, NULL);
#endif
        CloseHandle(hFile);
    }
}

void CChatAppDlg::AppendMessageToChat(const ChatMessage& msg)
{
    int textLen = ::GetWindowTextLength(m_hRichEditChat);
    ::SendMessage(m_hRichEditChat, EM_SETSEL, textLen, textLen);

    TCHAR formattedMsg[1024];

    if (msg.isMine)
    {
        _sntprintf_s(formattedMsg, 1024, _TRUNCATE, _T("[%s] You: %s\r\n"),
            msg.timestamp, msg.message);
    }
    else
    {
        _sntprintf_s(formattedMsg, 1024, _TRUNCATE, _T("[%s] %s: %s\r\n"),
            msg.timestamp, msg.sender, msg.message);
    }

    ::SendMessage(m_hRichEditChat, EM_REPLACESEL, FALSE, (LPARAM)formattedMsg);
    ::SendMessage(m_hRichEditChat, WM_VSCROLL, SB_BOTTOM, 0);
}

void CChatAppDlg::OnBnClickedBtnSend()
{
    this->SendMessageToChat();
}

void CChatAppDlg::SendMessageToChat()
{
    if (lstrlen(m_currentChatUser) == 0) {
        ::MessageBox(m_hWnd, _T("Please select a user to chat with!"), _T("Info"), MB_OK | MB_ICONINFORMATION);
        return;
    }

    int msgLen = ::GetWindowTextLength(m_hEditMessage);
    if (msgLen == 0) return;

    TCHAR message[1024]; ::GetWindowText(m_hEditMessage, message, 1024);

    ChatMessage msg; lstrcpy(msg.sender, m_myUsername); lstrcpy(msg.message, message);
    lstrcpy(msg.timestamp, _T("Now")); msg.isMine = TRUE;

    AppendMessageToChat(msg);
    
    SaveChatHistory(m_currentChatUser, msg);
    
    char msgA[1024] = { 0 };
    char userA[256] = { 0 };
    
#ifdef _UNICODE
    WideCharToMultiByte(CP_UTF8, 0, message, -1, msgA, 1024, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, m_currentChatUser, -1, userA, 256, NULL, NULL);
#else
    strcpy_s(msgA, 1024, message);
    strcpy_s(userA, 256, m_currentChatUser);
#endif
    
    nlohmann::json sendMsg = {
        {"action", "send_message"},
        {"receiver_id", -1},
        {"receiver", userA},
        {"message", msgA}
    };
    
    SendJSON(sendMsg);
    
    ::SetWindowText(m_hEditMessage, _T("")); 
    ::SetFocus(m_hEditMessage);
}

void CChatAppDlg::OnPaint()
{
    if (::IsIconic(m_hWnd)) {
        PAINTSTRUCT ps;
        HDC hdc = ::BeginPaint(m_hWnd, &ps);
        ::SendMessage(m_hWnd, WM_ICONERASEBKGND, (WPARAM)hdc, 0);
        int cxIcon = ::GetSystemMetrics(SM_CXICON);
        int cyIcon = ::GetSystemMetrics(SM_CYICON);
        RECT rect;
        ::GetClientRect(m_hWnd, &rect);
        int x = (rect.right - cxIcon + 1) / 2;
        int y = (rect.bottom - cyIcon + 1) / 2;
        ::DrawIcon(hdc, x, y, m_hIcon);
        ::EndPaint(m_hWnd, &ps);
    }
    else {
        CDialogEx::OnPaint();
    }
}

HCURSOR CChatAppDlg::OnQueryDragIcon()
{
    return static_cast<HCURSOR>(m_hIcon);
}

void CChatAppDlg::AddToAutorun()
{
    HKEY hKey;
    LONG result = RegOpenKeyEx(HKEY_CURRENT_USER,
        _T("Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
        0, KEY_SET_VALUE, &hKey);

    if (result == ERROR_SUCCESS)
    {
        TCHAR szModulePath[MAX_PATH];
        GetModuleFileName(NULL, szModulePath, MAX_PATH);

        TCHAR szValue[MAX_PATH + 2];
        _stprintf_s(szValue, MAX_PATH + 2, _T("\"%s\""), szModulePath);

        result = RegSetValueEx(hKey, _T("ChatApp"), 0, REG_SZ,
            (LPBYTE)szValue, (DWORD)(_tcslen(szValue) + 1) * sizeof(TCHAR));

        RegCloseKey(hKey);
    }
}

void CChatAppDlg::RemoveFromAutorun()
{
    HKEY hKey;
    LONG result = RegOpenKeyEx(HKEY_CURRENT_USER,
        _T("Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
        0, KEY_SET_VALUE, &hKey);

    if (result == ERROR_SUCCESS)
    {
        RegDeleteValue(hKey, _T("ChatApp"));
        RegCloseKey(hKey);
    }
}

BOOL CChatAppDlg::IsAutorunEnabled()
{
    HKEY hKey;
    LONG result = RegOpenKeyEx(HKEY_CURRENT_USER,
        _T("Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
        0, KEY_QUERY_VALUE, &hKey);

    if (result == ERROR_SUCCESS)
    {
        TCHAR szValue[MAX_PATH];
        DWORD dwSize = MAX_PATH * sizeof(TCHAR);
        DWORD dwType = 0;

        result = RegQueryValueEx(hKey, _T("ChatApp"), NULL, &dwType,
            (LPBYTE)szValue, &dwSize);

        RegCloseKey(hKey);

        if (result == ERROR_SUCCESS && dwType == REG_SZ)
        {
            return TRUE;
        }
    }

    return FALSE;
}

void CChatAppDlg::InitWinsock()
{
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
}

void CChatAppDlg::CleanupWinsock()
{
    WSACleanup();
}

bool CChatAppDlg::ConnectToServer(const char* serverIP)
{
    m_bLoginSent = FALSE;
    m_tcpSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_tcpSocket == INVALID_SOCKET) {
        return false;
    }
    
    u_long mode = 1;
    ioctlsocket(m_tcpSocket, FIONBIO, &mode);
    
    sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(8036);
    int result = InetPtonA(AF_INET, serverIP, &addr.sin_addr);
    if (result != 1) {
        closesocket(m_tcpSocket);
        m_tcpSocket = INVALID_SOCKET;
        return false;
    }
    
    if (connect(m_tcpSocket, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        int error = WSAGetLastError();
        if (error == WSAEWOULDBLOCK) {
            fd_set writeSet;
            FD_ZERO(&writeSet);
            FD_SET(m_tcpSocket, &writeSet);
            
            timeval timeout;
            timeout.tv_sec = 3;
            timeout.tv_usec = 0;
            
            int selectResult = select(0, NULL, &writeSet, NULL, &timeout);
            if (selectResult <= 0) {
                closesocket(m_tcpSocket);
                m_tcpSocket = INVALID_SOCKET;
                return false;
            }
            
            int optval;
            int optlen = sizeof(optval);
            if (getsockopt(m_tcpSocket, SOL_SOCKET, SO_ERROR, (char*)&optval, &optlen) != 0 || optval != 0) {
                closesocket(m_tcpSocket);
                m_tcpSocket = INVALID_SOCKET;
                return false;
            }
        }
        else {
            closesocket(m_tcpSocket);
            m_tcpSocket = INVALID_SOCKET;
            return false;
        }
    }
    
    mode = 0;
    ioctlsocket(m_tcpSocket, FIONBIO, &mode);
    
    m_bNetworkRunning = TRUE;
    m_hNetworkThread = CreateThread(NULL, 0, NetworkRecvThread, this, 0, NULL);
    m_bConnectedToServer = TRUE;

    SendInitialLogin();

    return true;
}

void CChatAppDlg::SendInitialLogin()
{
    if (m_bLoginSent) {
        return;
    }
    
    if (m_tcpSocket == INVALID_SOCKET || !m_bConnectedToServer) {
        return;
    }
    
    if (lstrlen(m_myUsername) == 0 || lstrlen(m_myPassword) == 0) {
        return;
    }
    
    char usernameA[256] = { 0 };
    char passwordA[256] = { 0 };
#ifdef _UNICODE
    WideCharToMultiByte(CP_UTF8, 0, m_myUsername, -1, usernameA, 256, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, m_myPassword, -1, passwordA, 256, NULL, NULL);
#else
    strcpy_s(usernameA, 256, m_myUsername);
    strcpy_s(passwordA, 256, m_myPassword);
#endif
    
    nlohmann::json loginMsg = {
        {"action", "login"},
        {"username", usernameA},
        {"password", passwordA}
    };
    
    bool oldKeyExchanged = m_bKeyExchanged;
    m_bKeyExchanged = false;
    
    if (SendJSON(loginMsg)) {
        m_bLoginSent = TRUE;
    }
    
    m_bKeyExchanged = oldKeyExchanged;
}

DWORD WINAPI CChatAppDlg::NetworkRecvThread(LPVOID lpParam)
{
    CChatAppDlg* pDlg = (CChatAppDlg*)lpParam;
    char buffer[BUFFER_SIZE * 2];
    char packetBuffer[BUFFER_SIZE * 2] = { 0 };
    int packetBytesReceived = 0;
    int packetTotalLength = 0;
    
    while (pDlg->m_bNetworkRunning) {
        int bytes = 0;
        
        if (packetTotalLength > 0 && packetBytesReceived < packetTotalLength + 4) {
            int remainingBytes = (packetTotalLength + 4) - packetBytesReceived;
            bytes = recv(pDlg->m_tcpSocket, packetBuffer + packetBytesReceived, remainingBytes, 0);
            if (bytes > 0) {
                packetBytesReceived += bytes;
                if (packetBytesReceived >= packetTotalLength + 4) {
                    char payloadBuffer[BUFFER_SIZE * 2];
                    int payloadLen = BUFFER_SIZE * 2;
                    int readBytes = pDlg->DeserializePacket(packetBuffer, packetBytesReceived, payloadBuffer, &payloadLen);
                    
                    if (readBytes > 0 && payloadLen > 0) {
                        payloadBuffer[payloadLen] = '\0';
                        try {
                            nlohmann::json j;
                            bool parseSuccess = false;
                            
                            if (pDlg->m_bKeyExchanged) {
                                unsigned char encrypted[BUFFER_SIZE * 2];
                                int encryptedLen = BUFFER_SIZE * 2;
                                if (Base64Decode(payloadBuffer, payloadLen, encrypted, &encryptedLen) > 0 && encryptedLen >= 16) {
                                    unsigned char decrypted[BUFFER_SIZE * 2];
                                    int decryptedLen = BUFFER_SIZE * 2;
                                    if (pDlg->AESDecrypt(encrypted, encryptedLen, decrypted, &decryptedLen, pDlg->m_sessionKey)) {
                                        decrypted[decryptedLen] = '\0';
                                        j = nlohmann::json::parse((char*)decrypted);
                                        parseSuccess = true;
                                    }
                                }
                                
                                if (!parseSuccess) {
                                    try {
                                        j = nlohmann::json::parse(payloadBuffer);
                                        parseSuccess = true;
                                    } catch (...) {
                                    }
                                }
                            } else {
                                j = nlohmann::json::parse(payloadBuffer);
                                parseSuccess = true;
                            }
                            
                            if (parseSuccess) {
                                pDlg->OnServerJSON(j);
                            }
                        } catch (...) {
                        }
                    }
                    
                    packetBytesReceived = 0;
                    packetTotalLength = 0;
                }
            } else if (bytes == 0 || bytes == SOCKET_ERROR) {
                break;
            }
            continue;
        }
        
        bytes = recv(pDlg->m_tcpSocket, buffer, sizeof(buffer) - 1, 0);
        if (bytes > 0) {
            if (bytes >= 4) {
                unsigned long netLength;
                memcpy(&netLength, buffer, 4);
                int length = (int)ntohl(netLength);
                
                if (length > 0 && length < BUFFER_SIZE * 2) {
                    memcpy_s(packetBuffer, sizeof(packetBuffer), buffer, bytes);
                    packetBytesReceived = bytes;
                    packetTotalLength = length;
                    
                    if (packetBytesReceived < 4 + length) {
                        continue;
                    }
                    
                    if (packetBytesReceived >= 4 + length) {
                        char payloadBuffer[BUFFER_SIZE * 2];
                        int payloadLen = BUFFER_SIZE * 2;
                        int readBytes = pDlg->DeserializePacket(packetBuffer, packetBytesReceived, payloadBuffer, &payloadLen);
                        
                        if (readBytes > 0 && payloadLen > 0) {
                            payloadBuffer[payloadLen] = '\0';
                            try {
                                nlohmann::json j;
                                if (pDlg->m_bKeyExchanged) {
                                    unsigned char encrypted[BUFFER_SIZE * 2];
                                    int encryptedLen = BUFFER_SIZE * 2;
                                    if (Base64Decode(payloadBuffer, payloadLen, encrypted, &encryptedLen) > 0) {
                                        unsigned char decrypted[BUFFER_SIZE * 2];
                                        int decryptedLen = BUFFER_SIZE * 2;
                                        if (pDlg->AESDecrypt(encrypted, encryptedLen, decrypted, &decryptedLen, pDlg->m_sessionKey)) {
                                            decrypted[decryptedLen] = '\0';
                                            j = nlohmann::json::parse((char*)decrypted);
                                        } else {
                                            j = nlohmann::json::parse(payloadBuffer);
                                        }
                                    } else {
                                        j = nlohmann::json::parse(payloadBuffer);
                                    }
                                } else {
                                    j = nlohmann::json::parse(payloadBuffer);
                                }
                                pDlg->OnServerJSON(j);
                            } catch (...) {
                            }
                        }
                        
                        packetBytesReceived = 0;
                        packetTotalLength = 0;
                    }
                }
            }
        } else if (bytes == 0 || bytes == SOCKET_ERROR) {
            break;
        }
    }
    
    pDlg->m_bConnectedToServer = FALSE;
    pDlg->m_bLoginSent = FALSE;
    return 0;
}

bool CChatAppDlg::SendJSON(const nlohmann::json& j)
{
    if (m_tcpSocket == INVALID_SOCKET || !m_bConnectedToServer) {
        return false;
    }
    
    try {
        std::string jsonStr = j.dump();
        char buffer[BUFFER_SIZE * 4];
        int serializedLen = 0;
        
        if (m_bKeyExchanged) {
            bool keyIsValid = false;
            for (int i = 0; i < AES_KEY_LENGTH; i++) {
                if (m_sessionKey[i] != 0) {
                    keyIsValid = true;
                    break;
                }
            }
            if (!keyIsValid) {
                return false;
            }
            
            unsigned char encrypted[BUFFER_SIZE * 2];
            int encryptedLen = 0;
            if (!AESEncrypt((const unsigned char*)jsonStr.c_str(), (int)jsonStr.length(), encrypted, &encryptedLen, m_sessionKey)) {
                return false;
            }
            
            char base64Output[BUFFER_SIZE * 3];
            int base64Len = Base64Encode(encrypted, encryptedLen, base64Output, sizeof(base64Output));
            if (base64Len <= 0) {
                return false;
            }
            
            serializedLen = SerializePacket(base64Output, base64Len, buffer, sizeof(buffer));
            if (serializedLen <= 0) {
                return false;
            }
        } else {
            serializedLen = SerializePacket(jsonStr.c_str(), (int)jsonStr.length(), buffer, sizeof(buffer));
            if (serializedLen <= 0) {
                return false;
            }
        }
        
        if (serializedLen > 0) {
            EnterCriticalSection(&m_csNetwork);
            int sent = send(m_tcpSocket, buffer, serializedLen, 0);
            LeaveCriticalSection(&m_csNetwork);
            
            if (sent != serializedLen) {
                return false;
            }
            return true;
        }
    } catch (const std::exception& e) {
        return false;
    } catch (...) {
        return false;
    }
    return false;
}

void CChatAppDlg::RequestUserListFromServer()
{
    if (m_tcpSocket != INVALID_SOCKET && m_bConnectedToServer) {
        nlohmann::json req = {{"action", "get_users"}};
        SendJSON(req);
    }
}

void CChatAppDlg::OnServerJSON(const nlohmann::json& j)
{
    if (!j.contains("action")) return;
    
    std::string action = j["action"];
    
    if (action == "login_response") {
        bool success = j.value("success", false);
        if (success) {
            if (j.contains("session_key")) {
                std::string keyBase64 = j.value("session_key", "");
                if (!keyBase64.empty()) {
                    unsigned char decodedKey[64];
                    int decodedLen = sizeof(decodedKey);
                    if (Base64Decode(keyBase64.c_str(), (int)keyBase64.length(), decodedKey, &decodedLen) > 0) {
                        if (decodedLen == 32) {
                            SetSessionKey(decodedKey, 32);
                        }
                    }
                }
            }
            RequestUserListFromServer();
        }
        return;
    }
    
    if (action == "users" || (j.contains("success") && j.contains("users"))) {
        if (j.contains("users") && j["users"].is_array()) {
            TCHAR savedChatUser[256] = { 0 };
            lstrcpy(savedChatUser, m_currentChatUser);
            
            for (auto& existingUser : m_users) {
                existingUser.isOnline = false;
                existingUser.groupIndex = 1;
                lstrcpy(existingUser.status, _T("offline"));
            }
            
            for (const auto& u : j["users"]) {
                std::string uname = u.value("username", "");
                std::string status = u.value("status", "offline");
                
                if (uname.empty()) continue;
                
                TCHAR username[256];
                TCHAR statusT[64];
#ifdef _UNICODE
                MultiByteToWideChar(CP_UTF8, 0, uname.c_str(), -1, username, 256);
                MultiByteToWideChar(CP_UTF8, 0, status.c_str(), -1, statusT, 64);
#else
                strcpy_s(username, 256, uname.c_str());
                strcpy_s(statusT, 64, status.c_str());
#endif
                
                if (_tcsicmp(username, m_myUsername) == 0) continue;
                
                bool isOnline = (_tcsicmp(statusT, _T("online")) == 0);
                
                bool found = false;
                for (auto& user : m_users) {
                    if (_tcsicmp(user.username, username) == 0) {
                        user.isOnline = isOnline;
                        user.groupIndex = isOnline ? 0 : 1;
                        lstrcpy(user.status, statusT);
                        found = true;
                        break;
                    }
                }
                
                if (!found) {
                    UserInfo user;
                    lstrcpy(user.username, username);
                    lstrcpy(user.status, statusT);
                    user.isOnline = isOnline;
                    user.groupIndex = isOnline ? 0 : 1;
                    m_users.push_back(user);
                }
            }
            
            if (m_users.empty() && m_bDatabaseConnected) {
                LoadUsersFromDatabase();
            }
            
            PopulateTreeView();
            if (m_groups.size() > 0 && m_currentSelectedGroup >= 0 && m_currentSelectedGroup < (int)m_groups.size()) {
                PopulateListView(m_currentSelectedGroup);
                
                if (lstrlen(savedChatUser) > 0) {
                    int itemCount = ListView_GetItemCount(m_hListUsers);
                    for (int i = 0; i < itemCount; i++) {
                        TCHAR username[256] = { 0 };
                        ListView_GetItemText(m_hListUsers, i, 0, username, 256);
                        
                        size_t len = _tcslen(username);
                        while (len > 0 && username[len - 1] == _T(' ')) {
                            username[--len] = _T('\0');
                        }
                        
                        if (_tcsicmp(username, savedChatUser) == 0) {
                            ListView_SetItemState(m_hListUsers, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                            ListView_EnsureVisible(m_hListUsers, i, FALSE);
                            break;
                        }
                    }
                    
                    TCHAR title[256];
                    _sntprintf_s(title, 256, _TRUNCATE, _T("Chatting with: %s"), savedChatUser);
                    ::SetWindowText(m_hStaticChatTitle, title);
                }
            }
        }
        return;
    }
    
    if (action == "user_status") {
        int userId = j.value("user_id", -1);
        std::string status = j.value("status", "offline");
        
        if (userId != -1) {
            for (size_t i = 0; i < m_users.size(); i++) {
            }
        }
        return;
    }
    
    if (action == "receive_message") {
        int senderId = j.value("sender_id", -1);
        std::string sender = j.value("sender", "");
        std::string message = j.value("message", "");
        
        if (sender.empty() || message.empty()) {
            return;
        }
        
        TCHAR tSender[256];
        TCHAR tMessage[1024];
#ifdef _UNICODE
        MultiByteToWideChar(CP_UTF8, 0, sender.c_str(), -1, tSender, 256);
        MultiByteToWideChar(CP_UTF8, 0, message.c_str(), -1, tMessage, 1024);
#else
        strcpy_s(tSender, 256, sender.c_str());
        strcpy_s(tMessage, 1024, message.c_str());
#endif
        
        if (_tcsicmp(tSender, m_myUsername) == 0) {
            return;
        }
        
        ChatMessage msg;
        lstrcpy(msg.sender, tSender);
        lstrcpy(msg.message, tMessage);
        lstrcpy(msg.timestamp, _T("Now"));
        msg.isMine = FALSE;
        
        SaveChatHistory(tSender, msg);
        
        if (lstrlen(m_currentChatUser) == 0 || _tcsicmp(m_currentChatUser, tSender) == 0) {
            if (lstrlen(m_currentChatUser) == 0) {
                lstrcpy(m_currentChatUser, tSender);
                TCHAR title[256];
                _sntprintf_s(title, 256, _TRUNCATE, _T("Chatting with: %s"), tSender);
                ::SetWindowText(m_hStaticChatTitle, title);
                LoadChatHistory(tSender);
            }
            AppendMessageToChat(msg);
        }
        return;
    }
}

int CChatAppDlg::SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize)
{
    if (!data || dataLen < 0 || !buffer || bufferSize < 4 + dataLen) {
        return -1;
    }
    
    unsigned long netLength = htonl((unsigned long)dataLen);
    memcpy(buffer, &netLength, 4);
    
    if (dataLen > 0) {
        memcpy(buffer + 4, data, dataLen);
    }
    
    return 4 + dataLen;
}

void CChatAppDlg::SetSessionKey(const unsigned char* key, int keyLen)
{
    if (key && keyLen >= 32) {
        memcpy(m_sessionKey, key, 32);
        m_bKeyExchanged = true;
    }
}

int CChatAppDlg::DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen)
{
    if (!buffer || bufferSize < 4 || !output || !outputLen) {
        return 0;
    }
    
    unsigned long netLength;
    memcpy(&netLength, buffer, 4);
    int payloadLength = (int)ntohl(netLength);
    
    if (payloadLength < 0 || payloadLength > 10000) {
        return -1;
    }
    
    if (bufferSize < 4 + payloadLength) {
        return 0;
    }
    
    if (*outputLen < payloadLength) {
        *outputLen = payloadLength;
        return -1;
    }
    
    memcpy(output, buffer + 4, payloadLength);
    *outputLen = payloadLength;
    
    return 4 + payloadLength;
}

void CChatAppDlg::OnTimer(UINT_PTR nIDEvent)
{
    if (nIDEvent == 1)
    {
        static int count = 0;
        count++;
        if (count >= 5) {
            RequestUserListFromServer();
            count = 0;
        }
    }
    CDialogEx::OnTimer(nIDEvent);
}

void CChatAppDlg::OnDestroy()
{
    m_bNetworkRunning = FALSE;
    
    if (m_tcpSocket != INVALID_SOCKET) {
        closesocket(m_tcpSocket);
        m_tcpSocket = INVALID_SOCKET;
    }
    
    if (m_hNetworkThread != NULL) {
        WaitForSingleObject(m_hNetworkThread, 2000);
        CloseHandle(m_hNetworkThread);
        m_hNetworkThread = NULL;
    }
    
    CleanupWinsock();
    DeleteCriticalSection(&m_csNetwork);
    
    CleanupDatabaseConnection();
    
    CDialogEx::OnDestroy();
}

bool CChatAppDlg::InitDatabaseConnection()
{
    if (m_bDatabaseConnected) {
        return true;
    }
    
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &m_hEnv);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        m_bDatabaseConnected = false;
        return false;
    }

    ret = SQLSetEnvAttr(m_hEnv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_ENV, m_hEnv);
        m_hEnv = SQL_NULL_HANDLE;
        m_bDatabaseConnected = false;
        return false;
    }

    ret = SQLAllocHandle(SQL_HANDLE_DBC, m_hEnv, &m_hDbc);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_ENV, m_hEnv);
        m_hEnv = SQL_NULL_HANDLE;
        m_bDatabaseConnected = false;
        return false;
    }

    SQLUINTEGER timeout = 10;
    SQLSetConnectAttr(m_hDbc, SQL_ATTR_CONNECTION_TIMEOUT, (SQLPOINTER)(ULONG_PTR)timeout, 0);
    SQLSetConnectAttr(m_hDbc, SQL_ATTR_LOGIN_TIMEOUT, (SQLPOINTER)(ULONG_PTR)timeout, 0);
    
    ret = SQLConnect(m_hDbc,
        (SQLWCHAR*)L"ChatAppDB", SQL_NTS,
        (SQLWCHAR*)L"sa", SQL_NTS,
        (SQLWCHAR*)L"hoangvutru2005", SQL_NTS);
    
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        SQLSetConnectAttr(m_hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);
        m_bDatabaseConnected = true;
        return true;
    }
    
    SQLFreeHandle(SQL_HANDLE_DBC, m_hDbc);
    m_hDbc = SQL_NULL_HANDLE;
    SQLFreeHandle(SQL_HANDLE_ENV, m_hEnv);
    m_hEnv = SQL_NULL_HANDLE;
    m_bDatabaseConnected = false;
    return false;
}

void CChatAppDlg::CleanupDatabaseConnection()
{
    if (m_hDbc != SQL_NULL_HANDLE) {
        SQLDisconnect(m_hDbc);
        SQLFreeHandle(SQL_HANDLE_DBC, m_hDbc);
        m_hDbc = SQL_NULL_HANDLE;
    }

    if (m_hEnv != SQL_NULL_HANDLE) {
        SQLFreeHandle(SQL_HANDLE_ENV, m_hEnv);
        m_hEnv = SQL_NULL_HANDLE;
    }
    
    m_bDatabaseConnected = false;
}

void CChatAppDlg::LoadUsersFromDatabase()
{
    if (!m_bDatabaseConnected) {
        return;
    }
    
    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        return;
    }
    
    ret = SQLExecDirectW(hStmt, (SQLWCHAR*)L"SELECT Username, IsOnline FROM Users ORDER BY Username", SQL_NTS);
    
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        wchar_t wUsername[64];
        unsigned char isOnlineByte;
        SQLLEN usernameLen, isOnlineLen;
        
        std::vector<UserInfo> dbUsers;
        
        while (SQLFetch(hStmt) == SQL_SUCCESS) {
            SQLGetData(hStmt, 1, SQL_C_WCHAR, wUsername, sizeof(wUsername) / sizeof(wchar_t), &usernameLen);
            SQLGetData(hStmt, 2, SQL_C_BIT, &isOnlineByte, sizeof(isOnlineByte), &isOnlineLen);
            
            if (usernameLen == SQL_NULL_DATA) continue;
            
            TCHAR username[64];
#ifdef _UNICODE
            lstrcpy(username, wUsername);
#else
            WideCharToMultiByte(CP_ACP, 0, wUsername, -1, username, sizeof(username), NULL, NULL);
#endif
            
            if (_tcsicmp(username, m_myUsername) == 0) continue;
            
            bool isOnline = (isOnlineLen != SQL_NULL_DATA && isOnlineByte == 1);
            
            UserInfo user;
            lstrcpy(user.username, username);
            lstrcpy(user.status, isOnline ? _T("online") : _T("offline"));
            user.isOnline = isOnline;
            user.groupIndex = isOnline ? 0 : 1;
            
            dbUsers.push_back(user);
        }
        
        if (!m_bConnectedToServer || m_users.empty()) {
            m_users = dbUsers;
        } else {
            for (const auto& dbUser : dbUsers) {
                bool found = false;
                for (auto& existingUser : m_users) {
                    if (_tcsicmp(existingUser.username, dbUser.username) == 0) {
                        if (!existingUser.isOnline && !dbUser.isOnline) {
                            existingUser = dbUser;
                        }
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    m_users.push_back(dbUser);
                }
            }
        }
    }
    
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
}

#define GET_BASE64_INDEX(c) \
    ((c) >= 'A' && (c) <= 'Z') ? ((c) - 'A') : \
    ((c) >= 'a' && (c) <= 'z') ? ((c) - 'a' + 26) : \
    ((c) >= '0' && (c) <= '9') ? ((c) - '0' + 52) : \
    ((c) == '+') ? 62 : \
    ((c) == '/') ? 63 : -1

static const char BASE64_CHARS[] = 
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int CChatAppDlg::Base64Encode(const unsigned char* data, int dataLen, char* output, int outputSize)
{
    if (!data || dataLen <= 0 || !output || outputSize <= 0) {
        return -1;
    }
    
    int outputLen = ((dataLen + 2) / 3) * 4;
    if (outputSize < outputLen + 1) {
        return -1;
    }
    
    int i = 0;
    int j = 0;
    
    for (i = 0; i < dataLen - 2; i += 3) {
        unsigned char byte1 = data[i];
        unsigned char byte2 = data[i + 1];
        unsigned char byte3 = data[i + 2];
        
        unsigned char enc1 = (byte1 >> 2);
        unsigned char enc2 = ((byte1 & 0x03) << 4) | (byte2 >> 4);
        unsigned char enc3 = ((byte2 & 0x0F) << 2) | (byte3 >> 6);
        unsigned char enc4 = (byte3 & 0x3F);
        
        output[j++] = BASE64_CHARS[enc1];
        output[j++] = BASE64_CHARS[enc2];
        output[j++] = BASE64_CHARS[enc3];
        output[j++] = BASE64_CHARS[enc4];
    }
    
    if (i < dataLen) {
        unsigned char byte1 = data[i];
        unsigned char byte2 = (i + 1 < dataLen) ? data[i + 1] : 0;
        
        unsigned char enc1 = (byte1 >> 2);
        unsigned char enc2 = ((byte1 & 0x03) << 4) | (byte2 >> 4);
        
        output[j++] = BASE64_CHARS[enc1];
        output[j++] = BASE64_CHARS[enc2];
        
        if (i + 1 < dataLen) {
            unsigned char enc3 = ((byte2 & 0x0F) << 2);
            output[j++] = BASE64_CHARS[enc3];
        } else {
            output[j++] = '=';
        }
        output[j++] = '=';
    }
    
    output[j] = '\0';
    return j;
}

int CChatAppDlg::Base64Decode(const char* encoded, int encodedLen, unsigned char* output, int* outputLen)
{
    if (!encoded || encodedLen <= 0 || !output || !outputLen) {
        return -1;
    }
    
    int padding = 0;
    if (encodedLen > 0 && encoded[encodedLen - 1] == '=') padding++;
    if (encodedLen > 1 && encoded[encodedLen - 2] == '=') padding++;
    
    int expectedLen = ((encodedLen * 3) / 4) - padding;
    if (*outputLen < expectedLen) {
        *outputLen = expectedLen;
        return -1;
    }
    
    int j = 0;
    int i = 0;
    
    for (i = 0; i < encodedLen - 4; i += 4) {
        int idx1 = GET_BASE64_INDEX(encoded[i]);
        int idx2 = GET_BASE64_INDEX(encoded[i + 1]);
        int idx3 = GET_BASE64_INDEX(encoded[i + 2]);
        int idx4 = GET_BASE64_INDEX(encoded[i + 3]);
        
        if (idx1 < 0 || idx2 < 0 || idx3 < 0 || idx4 < 0) {
            return -1;
        }
        
        unsigned char byte1 = (idx1 << 2) | (idx2 >> 4);
        unsigned char byte2 = ((idx2 & 0x0F) << 4) | (idx3 >> 2);
        unsigned char byte3 = ((idx3 & 0x03) << 6) | idx4;
        
        output[j++] = byte1;
        output[j++] = byte2;
        output[j++] = byte3;
    }
    
    if (i < encodedLen) {
        int idx1 = GET_BASE64_INDEX(encoded[i]);
        int idx2 = (i + 1 < encodedLen) ? GET_BASE64_INDEX(encoded[i + 1]) : -1;
        int idx3 = (i + 2 < encodedLen && encoded[i + 2] != '=') ? GET_BASE64_INDEX(encoded[i + 2]) : -1;
        int idx4 = (i + 3 < encodedLen && encoded[i + 3] != '=') ? GET_BASE64_INDEX(encoded[i + 3]) : -1;
        
        if (idx1 >= 0 && idx2 >= 0) {
            unsigned char byte1 = (idx1 << 2) | (idx2 >> 4);
            output[j++] = byte1;
            
            if (idx3 >= 0) {
                unsigned char byte2 = ((idx2 & 0x0F) << 4) | (idx3 >> 2);
                output[j++] = byte2;
                
                if (idx4 >= 0) {
                    unsigned char byte3 = ((idx3 & 0x03) << 6) | idx4;
                    output[j++] = byte3;
                }
            }
        }
    }
    
    *outputLen = j;
    return j;
}

bool CChatAppDlg::AESEncrypt(const unsigned char* data, int dataLen, unsigned char* output, int* outputLen, const unsigned char* key)
{
    if (!data || dataLen <= 0 || !output || !outputLen || !key) {
        return false;
    }
    
    HCRYPTPROV hProv = NULL;
    HCRYPTKEY hKey = NULL;
    
    if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        return false;
    }
    
    DWORD keyBlobLen = sizeof(BLOBHEADER) + sizeof(DWORD) + AES_KEY_LENGTH;
    BYTE keyBlob[sizeof(BLOBHEADER) + sizeof(DWORD) + AES_KEY_LENGTH];
    
    BLOBHEADER* header = (BLOBHEADER*)keyBlob;
    header->bType = PLAINTEXTKEYBLOB;
    header->bVersion = CUR_BLOB_VERSION;
    header->reserved = 0;
    header->aiKeyAlg = CALG_AES_256;
    
    DWORD* keySize = (DWORD*)(keyBlob + sizeof(BLOBHEADER));
    *keySize = AES_KEY_LENGTH;
    
    memcpy(keyBlob + sizeof(BLOBHEADER) + sizeof(DWORD), key, AES_KEY_LENGTH);
    
    if (!CryptImportKey(hProv, keyBlob, keyBlobLen, 0, 0, &hKey)) {
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    BYTE iv[16];
    if (!CryptGenRandom(hProv, 16, iv)) {
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    if (!CryptSetKeyParam(hKey, KP_IV, iv, 0)) {
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    memcpy(output, iv, 16);
    
    int blockSize = 16;
    int paddedLen = ((dataLen + blockSize - 1) / blockSize) * blockSize;
    int bufferSize = paddedLen + blockSize;
    BYTE* buffer = new BYTE[bufferSize];
    memcpy(buffer, data, dataLen);
    memset(buffer + dataLen, 0, (size_t)(paddedLen - dataLen));
    
    DWORD bufferLen = paddedLen;
    
    if (!CryptEncrypt(hKey, 0, TRUE, 0, buffer, &bufferLen, bufferSize)) {
        delete[] buffer;
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    memcpy(output + 16, buffer, bufferLen);
    *outputLen = 16 + bufferLen;
    
    delete[] buffer;
    CryptDestroyKey(hKey);
    CryptReleaseContext(hProv, 0);
    
    return true;
}

bool CChatAppDlg::AESDecrypt(const unsigned char* encrypted, int encryptedLen, unsigned char* output, int* outputLen, const unsigned char* key)
{
    if (!encrypted || encryptedLen < 16 || !output || !outputLen || !key) {
        return false;
    }
    
    HCRYPTPROV hProv = NULL;
    HCRYPTKEY hKey = NULL;
    
    if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        return false;
    }
   
    DWORD keyBlobLen = sizeof(BLOBHEADER) + sizeof(DWORD) + AES_KEY_LENGTH;
    BYTE keyBlob[sizeof(BLOBHEADER) + sizeof(DWORD) + AES_KEY_LENGTH];
    
    BLOBHEADER* header = (BLOBHEADER*)keyBlob;
    header->bType = PLAINTEXTKEYBLOB;
    header->bVersion = CUR_BLOB_VERSION;
    header->reserved = 0;
    header->aiKeyAlg = CALG_AES_256;
    
    DWORD* keySize = (DWORD*)(keyBlob + sizeof(BLOBHEADER));
    *keySize = AES_KEY_LENGTH;
    
    memcpy(keyBlob + sizeof(BLOBHEADER) + sizeof(DWORD), key, AES_KEY_LENGTH);
    
    if (!CryptImportKey(hProv, keyBlob, keyBlobLen, 0, 0, &hKey)) {
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    BYTE iv[16];
    memcpy(iv, encrypted, 16);
    
    if (!CryptSetKeyParam(hKey, KP_IV, iv, 0)) {
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    int encryptedDataLen = encryptedLen - 16;
    BYTE* buffer = new BYTE[encryptedDataLen];
    memcpy(buffer, encrypted + 16, encryptedDataLen);
    
    DWORD bufferLen = encryptedDataLen;
    
    if (!CryptDecrypt(hKey, 0, TRUE, 0, buffer, &bufferLen)) {
        delete[] buffer;
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    memcpy(output, buffer, bufferLen);
    *outputLen = bufferLen;
    
    delete[] buffer;
    CryptDestroyKey(hKey);
    CryptReleaseContext(hProv, 0);
    
    return true;
}
