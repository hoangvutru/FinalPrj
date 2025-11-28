#include "pch.h"
#include "ChatServerDlg.h"
#include <wincrypt.h>
#include <stdio.h>  

CChatServerDlg::CChatServerDlg()
    : m_tcpListenSocket(INVALID_SOCKET)
    , m_echoListenSocket(INVALID_SOCKET)
    , m_hTcpListenThread(NULL)
    , m_hEchoListenThread(NULL)
    , m_bRunning(false)
    , m_nextClientId(1)
    , m_hEnv(SQL_NULL_HANDLE)
    , m_hDbc(SQL_NULL_HANDLE)
    , m_bDatabaseConnected(false)
    , m_clientCount(0)
{
    InitializeCriticalSection(&m_csClients);
    InitializeCriticalSection(&m_csDB);
    memset(m_clients, 0, sizeof(m_clients));
}

CChatServerDlg::~CChatServerDlg()
{
    Cleanup();
    DeleteCriticalSection(&m_csClients);
    DeleteCriticalSection(&m_csDB);
}

void CChatServerDlg::InitWinsock()
{
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
}

void CChatServerDlg::Cleanup()
{
    m_bRunning = false;
    if (m_hTcpListenThread) {
        WaitForSingleObject(m_hTcpListenThread, 2000);
        CloseHandle(m_hTcpListenThread);
        m_hTcpListenThread = NULL;
    }
    if (m_hEchoListenThread) {
        WaitForSingleObject(m_hEchoListenThread, 2000);
        CloseHandle(m_hEchoListenThread);
        m_hEchoListenThread = NULL;
    }
    EnterCriticalSection(&m_csClients);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!m_clients[i].active) continue;
        ClientInfo& client = m_clients[i];
        if (client.socket != INVALID_SOCKET) {
            closesocket(client.socket);
        }
        if (client.hThread) {
            WaitForSingleObject(client.hThread, 1000);
            CloseHandle(client.hThread);
        }
    }
    m_clientCount = 0;
    memset(m_clients, 0, sizeof(m_clients));
    LeaveCriticalSection(&m_csClients);

    if (m_tcpListenSocket != INVALID_SOCKET) {
        closesocket(m_tcpListenSocket);
        m_tcpListenSocket = INVALID_SOCKET;
    }
    
    if (m_echoListenSocket != INVALID_SOCKET) {
        closesocket(m_echoListenSocket);
        m_echoListenSocket = INVALID_SOCKET;
    }

    CleanupDatabase();
    WSACleanup();
}

void CChatServerDlg::StartTcpServer()
{
    m_tcpListenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int opt = 1;
    setsockopt(m_tcpListenSocket, SOL_SOCKET, SO_REUSEADDR, (char*)&opt, sizeof(opt));
    sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(TCP_PORT);
    addr.sin_addr.s_addr = INADDR_ANY;

    bind(m_tcpListenSocket, (sockaddr*)&addr, sizeof(addr));
    listen(m_tcpListenSocket, SOMAXCONN);

    m_bRunning = true;
    m_hTcpListenThread = CreateThread(NULL, 0, TcpListenThread, this, 0, NULL);
}

DWORD WINAPI CChatServerDlg::TcpListenThread(LPVOID param)
{
    CChatServerDlg* pDlg = (CChatServerDlg*)param;

    while (pDlg->m_bRunning) {
        sockaddr_in clientAddr;
        int addrLen = sizeof(clientAddr);

        SOCKET clientSocket = accept(pDlg->m_tcpListenSocket, (sockaddr*)&clientAddr, &addrLen);

        if (clientSocket == INVALID_SOCKET) {
            if (!pDlg->m_bRunning) break;
            continue;
        }
        EnterCriticalSection(&pDlg->m_csClients);
        int clientIndex = -1;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (!pDlg->m_clients[i].active) {
                clientIndex = i;
                break;
            }
        }
        int newClientId = 0;
        if (clientIndex >= 0 && pDlg->m_clientCount < MAX_CLIENTS) {
            ClientInfo& client = pDlg->m_clients[clientIndex];
            memset(&client, 0, sizeof(ClientInfo));
            client.socket = clientSocket;
            client.addr = clientAddr;
            client.active = true;
            client.clientId = pDlg->m_nextClientId++;
            client.keyExchanged = false;
            memset(client.sessionKey, 0, AES_KEY_LENGTH);
            newClientId = client.clientId;
            
            pDlg->m_clientCount++;
        }
        LeaveCriticalSection(&pDlg->m_csClients);

        if (clientIndex < 0 || pDlg->m_clientCount >= MAX_CLIENTS) {
            closesocket(clientSocket);
            continue;
        }

        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &clientAddr.sin_addr, ip, INET_ADDRSTRLEN);

        ClientThreadData* threadData = new ClientThreadData();
        threadData->pDlg = pDlg;
        threadData->socket = clientSocket;
        threadData->clientId = newClientId;
        
        EnterCriticalSection(&pDlg->m_csClients);
        pDlg->m_clients[clientIndex].hThread = CreateThread(NULL, 0, TcpClientThread, threadData, 0, NULL);
        LeaveCriticalSection(&pDlg->m_csClients);
    }
    return 0;
}

DWORD WINAPI CChatServerDlg::TcpClientThread(LPVOID param)
{
    ClientThreadData* threadData = (ClientThreadData*)param;
    CChatServerDlg* pDlg = threadData->pDlg;
    SOCKET clientSocket = threadData->socket;
    int clientId = threadData->clientId;

    char buffer[BUFFER_SIZE * 2];
    bool authenticated = false;
    char username[64] = "";
    int userId = -1;

    char packetBuffer[BUFFER_SIZE * 2] = { 0 };
    int packetBytesReceived = 0;
    int packetTotalLength = 0;

    while (pDlg->m_bRunning) {
        int bytes = 0;
        
        if (packetTotalLength > 0 && packetBytesReceived < packetTotalLength + 4) {
            int remainingBytes = (packetTotalLength + 4) - packetBytesReceived;
            bytes = recv(clientSocket, packetBuffer + packetBytesReceived, remainingBytes, 0);
            if (bytes > 0) {
                packetBytesReceived += bytes;
                if (packetBytesReceived >= packetTotalLength + 4) {
                    // Complete packet received, parse JSON
                    char payloadBuffer[BUFFER_SIZE * 2];
                    int payloadLen = BUFFER_SIZE * 2;
                    int readBytes = pDlg->DeserializePacket(packetBuffer, packetBytesReceived, payloadBuffer, &payloadLen);
                    
                    if (readBytes > 0 && payloadLen > 0) {
                        EnterCriticalSection(&pDlg->m_csClients);
                        bool useDecryption = false;
                        unsigned char* sessionKey = nullptr;
                        for (int i = 0; i < MAX_CLIENTS; i++) {
                            if (!pDlg->m_clients[i].active) continue;
                            ClientInfo& client = pDlg->m_clients[i];
                            if (client.socket == clientSocket && client.keyExchanged) {
                                useDecryption = true;
                                sessionKey = client.sessionKey;
                                break;
                            }
                        }
                        LeaveCriticalSection(&pDlg->m_csClients);
                        
                        try {
                            nlohmann::json j;
                            if (useDecryption && sessionKey) {
                                if (!pDlg->ReceiveJSONEncrypted(clientSocket, j, sessionKey, payloadBuffer, payloadLen, payloadLen)) {
                                    packetBytesReceived = 0;
                                    packetTotalLength = 0;
                                    continue;
                                }
                            } else {
                                payloadBuffer[payloadLen] = '\0';
                                j = nlohmann::json::parse(payloadBuffer);
                            }
                            pDlg->HandleClientJSON(clientSocket, j, clientId, userId, authenticated, username);
                        } catch (const std::exception& e) {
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
        
        bytes = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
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
                            EnterCriticalSection(&pDlg->m_csClients);
                            bool useDecryption = false;
                            unsigned char* sessionKey = nullptr;
                            for (int i = 0; i < MAX_CLIENTS; i++) {
                                if (!pDlg->m_clients[i].active) continue;
                                ClientInfo& client = pDlg->m_clients[i];
                                if (client.socket == clientSocket && client.keyExchanged) {
                                    useDecryption = true;
                                    sessionKey = client.sessionKey;
                                    break;
                                }
                            }
                            LeaveCriticalSection(&pDlg->m_csClients);
                            
                            try {
                                nlohmann::json j;
                                if (useDecryption && sessionKey) {
                                    if (!pDlg->ReceiveJSONEncrypted(clientSocket, j, sessionKey, payloadBuffer, payloadLen, payloadLen)) {
                                        continue;
                                    }
                                } else {
                                    payloadBuffer[payloadLen] = '\0';
                                    j = nlohmann::json::parse(payloadBuffer);
                                }
                                pDlg->HandleClientJSON(clientSocket, j, clientId, userId, authenticated, username);
                            } catch (const std::exception& e) {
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
    
    closesocket(clientSocket);

    if (authenticated && userId > 0) {
        pDlg->UpdateUserOnlineStatus(userId, false);
    }

    EnterCriticalSection(&pDlg->m_csClients);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (pDlg->m_clients[i].active && pDlg->m_clients[i].socket == clientSocket) {
            pDlg->m_clients[i].active = false;
            memset(&pDlg->m_clients[i], 0, sizeof(ClientInfo));
            pDlg->m_clientCount--;
            break;
        }
    }
    LeaveCriticalSection(&pDlg->m_csClients);

    delete threadData;
    return 0;
}

void CChatServerDlg::InitDatabase()
{
    InitializeCriticalSection(&m_csDB);

    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_ENV, SQL_NULL_HANDLE, &m_hEnv);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        m_bDatabaseConnected = false;
        return;
    }

    ret = SQLSetEnvAttr(m_hEnv, SQL_ATTR_ODBC_VERSION, (SQLPOINTER)SQL_OV_ODBC3, 0);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_ENV, m_hEnv);
        m_bDatabaseConnected = false;
        return;
    }

    ret = SQLAllocHandle(SQL_HANDLE_DBC, m_hEnv, &m_hDbc);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_ENV, m_hEnv);
        m_bDatabaseConnected = false;
        return;
    }

    SQLUINTEGER timeout = 30;
    SQLSetConnectAttr(m_hDbc, SQL_ATTR_CONNECTION_TIMEOUT, (SQLPOINTER)(ULONG_PTR)timeout, 0);
    SQLSetConnectAttr(m_hDbc, SQL_ATTR_LOGIN_TIMEOUT, (SQLPOINTER)(ULONG_PTR)timeout, 0);
    const int MAX_RETRIES = 20;
    const int RETRY_DELAY_MS = 3000;
    bool connected = false;
    
    for (int attempt = 1; attempt <= MAX_RETRIES; attempt++) {

        ret = SQLConnect(m_hDbc,
            (SQLWCHAR*)L"ChatAppDB", SQL_NTS,
            (SQLWCHAR*)L"sa", SQL_NTS,
            (SQLWCHAR*)L"hoangvutru2005", SQL_NTS);
        
        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
            connected = true;
            break;
        }
        
        if (attempt < MAX_RETRIES) {
            Sleep(RETRY_DELAY_MS);
        }
    }
    
    if (!connected) {
        m_bDatabaseConnected = false;
        return;
    }

    SQLSetConnectAttr(m_hDbc, SQL_ATTR_AUTOCOMMIT, (SQLPOINTER)SQL_AUTOCOMMIT_ON, 0);

    m_bDatabaseConnected = true;

    TestDatabaseConnection();
    ResetAllUsersOffline();
}

void CChatServerDlg::TestDatabaseConnection()
{
    if (!m_bDatabaseConnected) {
        return;
    }
    
    EnterCriticalSection(&m_csDB);
    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        ret = SQLExecDirectW(hStmt, (SQLWCHAR*)L"SELECT 1", SQL_NTS);
        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
            SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
            LeaveCriticalSection(&m_csDB);
            return;
        }
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    }
    
    LeaveCriticalSection(&m_csDB);
}

void CChatServerDlg::CleanupDatabase()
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

void CChatServerDlg::LogSqlError(SQLSMALLINT handleType, SQLHANDLE handle, const wchar_t* context)
{
    UNREFERENCED_PARAMETER(handleType);
    UNREFERENCED_PARAMETER(handle);
    UNREFERENCED_PARAMETER(context);
}

bool CChatServerDlg::HashPassword(const char* password, char* hashHex, int hashHexSize)
{
    HCRYPTPROV hProv = NULL;
    HCRYPTHASH hHash = NULL;
    if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        return false;
    }

    if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
        CryptReleaseContext(hProv, 0);
        return false;
    }

    DWORD passwordLen = (DWORD)strlen(password);
    if (!CryptHashData(hHash, (BYTE*)password, passwordLen, 0)) {
        CryptDestroyHash(hHash);
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    DWORD hashLen = 32; 
    BYTE hash[32];
    DWORD dwHashLen = hashLen;
    if (!CryptGetHashParam(hHash, HP_HASHVAL, hash, &dwHashLen, 0)) {
        CryptDestroyHash(hHash);
        CryptReleaseContext(hProv, 0);
        return false;
    }

    if (hashHexSize < 65) { 
        CryptDestroyHash(hHash);
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    for (DWORD i = 0; i < hashLen; i++) {
        sprintf_s(hashHex + (i * 2), hashHexSize - (i * 2), "%02x", hash[i]);
    }
    hashHex[64] = '\0';
    
    CryptDestroyHash(hHash);
    CryptReleaseContext(hProv, 0);
    
        return true;
}

bool CChatServerDlg::RegisterUser(const char* username, const char* password)
{
    if (!m_bDatabaseConnected) {
        return false;
    }
    
    EnterCriticalSection(&m_csDB);
    wchar_t wUsername[64] = { 0 };
    int wUsernameLen = MultiByteToWideChar(CP_UTF8, 0, username, -1, wUsername, 64);
    if (wUsernameLen == 0 || wUsernameLen >= 64) {
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        LeaveCriticalSection(&m_csDB);
        return false;
    }

    ret = SQLPrepareW(hStmt, (SQLWCHAR*)L"SELECT UserID FROM Users WHERE Username=?", SQL_NTS);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    SQLLEN usernameLen = SQL_NTS;
    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
        50, 0, (SQLPOINTER)wUsername, 0, &usernameLen);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    ret = SQLExecute(hStmt);
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        ret = SQLFetch(hStmt);
        if (ret == SQL_SUCCESS) {
            SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
            LeaveCriticalSection(&m_csDB);
            return false;
        }
    }
    
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    
    char passwordHash[65] = { 0 };
    if (!HashPassword(password, passwordHash, sizeof(passwordHash))) {
        LeaveCriticalSection(&m_csDB);
    return false;
}

    wchar_t wPasswordHash[128] = { 0 };
    int wHashLen = MultiByteToWideChar(CP_UTF8, 0, passwordHash, -1, wPasswordHash, 128);
    if (wHashLen == 0 || wHashLen >= 128) {
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    ret = SQLPrepareW(hStmt, (SQLWCHAR*)L"INSERT INTO Users (Username, Password, IsOnline) VALUES (?, ?, 0)", SQL_NTS);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    usernameLen = SQL_NTS;
    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
        50, 0, (SQLPOINTER)wUsername, 0, &usernameLen);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    SQLLEN hashLen = SQL_NTS;
    ret = SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
        255, 0, (SQLPOINTER)wPasswordHash, 0, &hashLen);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    ret = SQLExecute(hStmt);
    
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLWCHAR sqlState[6];
        SQLINTEGER nativeError;
        SQLWCHAR messageText[256];
        SQLSMALLINT textLength;
        
        SQLGetDiagRecW(SQL_HANDLE_STMT, hStmt, 1, sqlState, &nativeError, messageText, 256, &textLength);
        
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return false;
    }
    
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    
    SQLEndTran(SQL_HANDLE_DBC, m_hDbc, SQL_COMMIT);
    
    bool success = false;
    SQLHSTMT hVerifyStmt;
    ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hVerifyStmt);
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        ret = SQLPrepareW(hVerifyStmt, (SQLWCHAR*)L"SELECT UserID FROM Users WHERE Username=?", SQL_NTS);
        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
            SQLLEN verifyUsernameLen = SQL_NTS;
            ret = SQLBindParameter(hVerifyStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
                50, 0, (SQLPOINTER)wUsername, 0, &verifyUsernameLen);
            if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
                ret = SQLExecute(hVerifyStmt);
                if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
                    ret = SQLFetch(hVerifyStmt);
                    if (ret == SQL_SUCCESS) {
                        success = true;
                    }
                }
            }
        }
        SQLFreeHandle(SQL_HANDLE_STMT, hVerifyStmt);
    }
    
    LeaveCriticalSection(&m_csDB);
    
    return success;
}

int CChatServerDlg::AuthenticateUser(const char* username, const char* password)
{
    if (!m_bDatabaseConnected) {
        return -1;
    }
    EnterCriticalSection(&m_csDB);
    wchar_t wUsername[64] = { 0 };
    int wUsernameLen = MultiByteToWideChar(CP_UTF8, 0, username, -1, wUsername, 64);
    if (wUsernameLen == 0 || wUsernameLen >= 64) {
        LeaveCriticalSection(&m_csDB);
        return -1;
    }
    
    char passwordHash[65] = { 0 };
    if (!HashPassword(password, passwordHash, sizeof(passwordHash))) {
        LeaveCriticalSection(&m_csDB);
        return -1;
    }
    
    wchar_t wPasswordHash[128] = { 0 };
    int wHashLen = MultiByteToWideChar(CP_UTF8, 0, passwordHash, -1, wPasswordHash, 128);
    if (wHashLen == 0 || wHashLen >= 128) {
        LeaveCriticalSection(&m_csDB);
        return -1;
    }
    
    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        LeaveCriticalSection(&m_csDB);
        return -1;
    }
    
    ret = SQLPrepareW(hStmt, (SQLWCHAR*)L"SELECT UserID, Password FROM Users WHERE Username=?", SQL_NTS);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return -1;
    }
    SQLLEN usernameLen = SQL_NTS;
    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
        50, 0, (SQLPOINTER)wUsername, 0, &usernameLen);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return -1;
    }
    
    ret = SQLExecute(hStmt);
    
    int userId = -1;
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        ret = SQLFetch(hStmt);
        if (ret == SQL_SUCCESS) {
            SQLGetData(hStmt, 1, SQL_C_LONG, &userId, 0, NULL);
            
            wchar_t storedPwdW[256] = { 0 };//lay pass
            SQLLEN storedPwdLen = 0;
            ret = SQLGetData(hStmt, 2, SQL_C_WCHAR, storedPwdW, sizeof(storedPwdW), &storedPwdLen);
            
            if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
                if (storedPwdLen > 0 && storedPwdLen != SQL_NULL_DATA) {
                    int charCount = (int)(storedPwdLen / sizeof(wchar_t));
                    if (charCount > 0 && charCount < 256) {
                        storedPwdW[charCount] = L'\0';
                    }
                }
                
                char storedPwdA[256] = { 0 };
                int converted = WideCharToMultiByte(CP_UTF8, 0, storedPwdW, -1, storedPwdA, sizeof(storedPwdA), NULL, NULL);
                
                if (converted > 0) {
                    int len = (int)strlen(storedPwdA);
                    while (len > 0 && (storedPwdA[len-1] == ' ' || storedPwdA[len-1] == '\r' || storedPwdA[len-1] == '\n')) {
                        storedPwdA[--len] = '\0';
                    }
                    
                    if (strcmp(storedPwdA, passwordHash) == 0) {
                    } else {
                        userId = -1;
                    }
                } else {
                    userId = -1;
                }
            } else {
                userId = -1;
            }
        }
    }
    
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    LeaveCriticalSection(&m_csDB);
    return userId;
}

void CChatServerDlg::UpdateUserOnlineStatus(int userId, bool isOnline)
{
    if (!m_bDatabaseConnected || userId <= 0) {
        return;
    }
    
    EnterCriticalSection(&m_csDB);
    
    SQLHSTMT hStmt = SQL_NULL_HANDLE;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    bool updateSuccess = false;
    
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        ret = SQLPrepareW(hStmt, (SQLWCHAR*)L"UPDATE Users SET IsOnline = CAST(? AS bit) WHERE UserID = ?", SQL_NTS);
        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
            unsigned char onlineValue = isOnline ? 1 : 0;
            SQLLEN onlineInd = 0;
            SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_TINYINT, SQL_TINYINT, 0, 0, &onlineValue, 0, &onlineInd);
            
            SQLINTEGER userIdValue = userId;
            SQLLEN userIdInd = 0;
            SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_LONG, SQL_INTEGER, 0, 0, &userIdValue, 0, &userIdInd);
            
            ret = SQLExecute(hStmt);
            if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
                SQLLEN rowCount = 0;
                SQLRowCount(hStmt, &rowCount);
                if (rowCount > 0) {
                    updateSuccess = true;
                }
            }
        }
    }
    
    if (hStmt != SQL_NULL_HANDLE) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    }
    
    LeaveCriticalSection(&m_csDB);
    
    if (updateSuccess) {
        SQLEndTran(SQL_HANDLE_DBC, m_hDbc, SQL_COMMIT);
        BroadcastUserList();
    }
}

void CChatServerDlg::ResetAllUsersOffline()
{
    if (!m_bDatabaseConnected) return;

    EnterCriticalSection(&m_csDB);

    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);

    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        SQLExecDirectW(hStmt, (SQLWCHAR*)L"UPDATE Users SET IsOnline=0", SQL_NTS);
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    }

    LeaveCriticalSection(&m_csDB);
}

void CChatServerDlg::SaveMessage(int senderId, int receiverId, const char* message)
{
    if (!m_bDatabaseConnected) return;
    
    EnterCriticalSection(&m_csDB);
    
    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        LeaveCriticalSection(&m_csDB);
        return;
    }

    wchar_t wMessage[1024] = { 0 };
    int wMsgLen = MultiByteToWideChar(CP_UTF8, 0, message, -1, wMessage, 1024);
    if (wMsgLen == 0 || wMsgLen >= 1024) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return;
    }
    
    ret = SQLPrepareW(hStmt, (SQLWCHAR*)L"INSERT INTO Messages (SenderID, ReceiverID, MessageText) VALUES (?, ?, ?)", SQL_NTS);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return;
    }
    
    SQLLEN senderIdLen = 0;
    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_LONG, SQL_INTEGER,
        0, 0, &senderId, 0, &senderIdLen);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return;
    }

    SQLLEN receiverIdLen = 0;
    ret = SQLBindParameter(hStmt, 2, SQL_PARAM_INPUT, SQL_C_LONG, SQL_INTEGER,
        0, 0, &receiverId, 0, &receiverIdLen);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return;
    }

    SQLLEN messageLen = SQL_NTS;
    ret = SQLBindParameter(hStmt, 3, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
        0, 0, (SQLPOINTER)wMessage, 0, &messageLen);
    if (ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) {
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        LeaveCriticalSection(&m_csDB);
        return;
    }
    
    SQLExecute(hStmt);
    
    SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    LeaveCriticalSection(&m_csDB);
}

void CChatServerDlg::ServiceStartCore()
{
    InitDatabase();
    InitWinsock();
    StartTcpServer();
    StartEchoServer();
}

void CChatServerDlg::ServiceStopCore()
{
    Cleanup();
}

bool CChatServerDlg::SendJSON(SOCKET socket, const nlohmann::json& j)
{
    EnterCriticalSection(&m_csClients);
    bool useEncryption = false;
    unsigned char* sessionKey = nullptr;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!m_clients[i].active) continue;
        ClientInfo& client = m_clients[i];
        if (client.socket == socket && client.keyExchanged) {
            useEncryption = true;
            sessionKey = client.sessionKey;
            break;
        }
    }
    LeaveCriticalSection(&m_csClients);
    
    if (useEncryption && sessionKey) {
        return SendJSONEncrypted(socket, j, sessionKey);
    }
    
    try {
        std::string jsonStr = j.dump();
        char buffer[BUFFER_SIZE * 2];
        int serializedLen = SerializePacket(jsonStr.c_str(), (int)jsonStr.length(), buffer, sizeof(buffer));
        
        if (serializedLen > 0) {
            int sent = send(socket, buffer, serializedLen, 0);
            return (sent == serializedLen);
        }
    } catch (...) {
        return false;
    }
    return false;
}

void CChatServerDlg::HandleClientJSON(SOCKET socket, const nlohmann::json& j, int clientId, int& userId, bool& authenticated, char* username)
{
    if (!j.contains("action")) return;
    
    std::string action = j["action"];
    
    if (action == "register") {
        std::string uname = j.value("username", "");
        std::string pwd = j.value("password", "");
        
        if (!uname.empty() && !pwd.empty()) {
            bool success = RegisterUser(uname.c_str(), pwd.c_str());
            this->SendRegisterResponse(socket, success);
        } else {
            this->SendRegisterResponse(socket, false);
        }
        return;
    }
    
    if (action == "login") {
        std::string uname = j.value("username", "");
        std::string pwd = j.value("password", "");
        
        if (!uname.empty() && !pwd.empty()) {
            userId = AuthenticateUser(uname.c_str(), pwd.c_str());
            
            if (userId > 0) {
                strcpy_s(username, 64, uname.c_str());
                authenticated = true;
                
                unsigned char sessionKey[AES_KEY_LENGTH];
                GenerateAESKey(sessionKey, AES_KEY_LENGTH);
                
                EnterCriticalSection(&m_csClients);
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (!m_clients[i].active) continue;
                    ClientInfo& client = m_clients[i];
                    if (client.socket == socket) {
                        strcpy_s(client.username, sizeof(client.username), uname.c_str());
                        client.userId = userId;
                        memcpy(client.sessionKey, sessionKey, AES_KEY_LENGTH);
                        break;
                    }
                }
                LeaveCriticalSection(&m_csClients);
                
                UpdateUserOnlineStatus(userId, true);
                SendLoginResponse(socket, true, userId, sessionKey);
                SendUserList(socket);
                
                EnterCriticalSection(&m_csClients);
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (!m_clients[i].active) continue;
                    ClientInfo& client = m_clients[i];
                    if (client.socket == socket) {
                        client.keyExchanged = true;
                        break;
                    }
                }
                LeaveCriticalSection(&m_csClients);
                
                BroadcastUserListExcluding(socket);
            } else {
                SendLoginResponse(socket, false, -1);
            }
        } else {
            SendLoginResponse(socket, false, -1);
        }
        return;
    }
    
    if (action == "get_users") {
        SendUserList(socket);
        return;
    }
    
    if (action == "send_message" && authenticated) {
        std::string receiver = j.value("receiver", "");
        std::string message = j.value("message", "");
        
        if (!receiver.empty() && !message.empty()) {
            SendMessageToReceiver(socket, userId, receiver.c_str(), message.c_str());
        }
        return;
    }
}

void CChatServerDlg::SendLoginResponse(SOCKET socket, bool success, int userId, const unsigned char* sessionKey)
{
    nlohmann::json resp = {
        {"action", "login_response"},
        {"success", success},
        {"user_id", userId}
    };
    
    if (success && sessionKey) {
        char base64Key[256];
        int base64Len = Base64Encode(sessionKey, AES_KEY_LENGTH, base64Key, sizeof(base64Key));
        if (base64Len > 0) {
            resp["session_key"] = std::string(base64Key, base64Len);
        }
    }
    
    try {
        std::string jsonStr = resp.dump();
        char buffer[BUFFER_SIZE * 2];
        int serializedLen = SerializePacket(jsonStr.c_str(), (int)jsonStr.length(), buffer, sizeof(buffer));
        
        if (serializedLen > 0) {
            send(socket, buffer, serializedLen, 0);
        }
    } catch (...) {
    }
}

void CChatServerDlg::SendRegisterResponse(SOCKET socket, bool success)
{
    nlohmann::json resp = {
        {"action", "register_response"},
        {"success", success}
    };
    this->SendJSON(socket, resp);
}

void CChatServerDlg::SendUserList(SOCKET socket)
{
    if (!m_bDatabaseConnected) {
        nlohmann::json resp = {
            {"action", "users"},
            {"success", false},
            {"users", nlohmann::json::array()}
        };
        SendJSON(socket, resp);
        return;
    }
    
    nlohmann::json usersArray = nlohmann::json::array();
    
    EnterCriticalSection(&m_csDB);
    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        ret = SQLExecDirectW(hStmt, (SQLWCHAR*)L"SELECT Username, IsOnline FROM Users ORDER BY Username", SQL_NTS);
        
        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
            wchar_t wUsername[64];
            unsigned char isOnlineByte;
            SQLLEN usernameLen, isOnlineLen;
            char username[64];
            
            while (SQLFetch(hStmt) == SQL_SUCCESS) {
                SQLGetData(hStmt, 1, SQL_C_WCHAR, wUsername, sizeof(wUsername) / sizeof(wchar_t), &usernameLen);
                SQLGetData(hStmt, 2, SQL_C_BIT, &isOnlineByte, sizeof(isOnlineByte), &isOnlineLen);
                
                int convertedLen = WideCharToMultiByte(CP_UTF8, 0, wUsername, -1, username, sizeof(username), NULL, NULL);
                if (convertedLen > 0 && convertedLen < sizeof(username)) {
                    username[convertedLen - 1] = '\0';
                }
                
                bool isOnline = (isOnlineByte == 1);
                std::string status = isOnline ? "online" : "offline";
                
                nlohmann::json user = {
                    {"username", username},
                    {"status", status}
                };
                usersArray.push_back(user);
            }
        }
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    }
    LeaveCriticalSection(&m_csDB);
    
    nlohmann::json resp = {
        {"action", "users"},
        {"success", true},
        {"users", usersArray}
    };
    SendJSON(socket, resp);
}

void CChatServerDlg::BroadcastUserList()
{
    if (!m_bDatabaseConnected) return;
    
    nlohmann::json usersArray = nlohmann::json::array();
    
    EnterCriticalSection(&m_csDB);
    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        ret = SQLExecDirectW(hStmt, (SQLWCHAR*)L"SELECT Username, IsOnline FROM Users ORDER BY Username", SQL_NTS);
        
        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
            wchar_t wUsername[64];
            unsigned char isOnlineByte;
            SQLLEN usernameLen, isOnlineLen;
            char username[64];
            
            while (SQLFetch(hStmt) == SQL_SUCCESS) {
                SQLGetData(hStmt, 1, SQL_C_WCHAR, wUsername, sizeof(wUsername) / sizeof(wchar_t), &usernameLen);
                SQLGetData(hStmt, 2, SQL_C_BIT, &isOnlineByte, sizeof(isOnlineByte), &isOnlineLen);
                
                int convertedLen = WideCharToMultiByte(CP_UTF8, 0, wUsername, -1, username, sizeof(username), NULL, NULL);
                if (convertedLen > 0 && convertedLen < sizeof(username)) {
                    username[convertedLen - 1] = '\0';
                }
                
                bool isOnline = (isOnlineByte == 1);
                std::string status = isOnline ? "online" : "offline";
                
                nlohmann::json user = {
                    {"username", username},
                    {"status", status}
                };
                usersArray.push_back(user);
            }
        }
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    }
    LeaveCriticalSection(&m_csDB);
    
    nlohmann::json resp = {
        {"action", "users"},
        {"success", true},
        {"users", usersArray}
    };
    
    EnterCriticalSection(&m_csClients);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!m_clients[i].active) continue;
        ClientInfo& client = m_clients[i];
        if (client.socket != INVALID_SOCKET) {
            SendJSON(client.socket, resp);
        }
    }
    LeaveCriticalSection(&m_csClients);
}

void CChatServerDlg::BroadcastUserListExcluding(SOCKET excludeSocket)
{
    if (!m_bDatabaseConnected) return;
    
    nlohmann::json usersArray = nlohmann::json::array();
    
    EnterCriticalSection(&m_csDB);
    SQLHSTMT hStmt;
    SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
    
    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
        ret = SQLExecDirectW(hStmt, (SQLWCHAR*)L"SELECT Username, IsOnline FROM Users ORDER BY Username", SQL_NTS);
        
        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
            wchar_t wUsername[64];
            unsigned char isOnlineByte;
            SQLLEN usernameLen, isOnlineLen;
            char username[64];
            
            while (SQLFetch(hStmt) == SQL_SUCCESS) {
                SQLGetData(hStmt, 1, SQL_C_WCHAR, wUsername, sizeof(wUsername) / sizeof(wchar_t), &usernameLen);
                SQLGetData(hStmt, 2, SQL_C_BIT, &isOnlineByte, sizeof(isOnlineByte), &isOnlineLen);
                
                int convertedLen = WideCharToMultiByte(CP_UTF8, 0, wUsername, -1, username, sizeof(username), NULL, NULL);
                if (convertedLen > 0 && convertedLen < sizeof(username)) {
                    username[convertedLen - 1] = '\0';
                }
                
                bool isOnline = (isOnlineByte == 1);
                std::string status = isOnline ? "online" : "offline";
                
                nlohmann::json user = {
                    {"username", username},
                    {"status", status}
                };
                usersArray.push_back(user);
            }
        }
        SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
    }
    LeaveCriticalSection(&m_csDB);
    
    nlohmann::json resp = {
        {"action", "users"},
        {"success", true},
        {"users", usersArray}
    };
    
    try {
        std::string jsonStr = resp.dump();
        char buffer[BUFFER_SIZE * 2];
        int serializedLen = this->SerializePacket(jsonStr.c_str(), (int)jsonStr.length(), buffer, sizeof(buffer));
        
        if (serializedLen > 0) {
            EnterCriticalSection(&m_csClients);
            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (!m_clients[i].active) continue;
                ClientInfo& client = m_clients[i];
                if (client.socket != INVALID_SOCKET && client.socket != excludeSocket && client.userId > 0) {
                    send(client.socket, buffer, serializedLen, 0);
                }
            }
            LeaveCriticalSection(&m_csClients);
        }
    } catch (...) {
    }
}

void CChatServerDlg::SendMessageToReceiver(SOCKET senderSocket, int senderUserId, const char* receiverUsername, const char* message)
{
    int receiverUserId = -1;
    SOCKET receiverSocket = INVALID_SOCKET;
    char senderUsername[64] = "";
    
    EnterCriticalSection(&m_csClients);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!m_clients[i].active) continue;
        ClientInfo& client = m_clients[i];
        if (client.socket == senderSocket && client.userId == senderUserId) {
            strcpy_s(senderUsername, sizeof(senderUsername), client.username);
            break;
        }
    }
    LeaveCriticalSection(&m_csClients);
    
    if (strlen(senderUsername) == 0) {
        return;
    }
    
    EnterCriticalSection(&m_csClients);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!m_clients[i].active) continue;
        ClientInfo& client = m_clients[i];
        if (strcmp(client.username, receiverUsername) == 0) {
            receiverUserId = client.userId;
            receiverSocket = client.socket;
            break;
        }
    }
    LeaveCriticalSection(&m_csClients);
    
    if (receiverUserId <= 0) {
        EnterCriticalSection(&m_csDB);
        SQLHSTMT hStmt;
        SQLRETURN ret = SQLAllocHandle(SQL_HANDLE_STMT, m_hDbc, &hStmt);
        
        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
            wchar_t wReceiverUsername[64] = { 0 };
            int wReceiverLen = MultiByteToWideChar(CP_UTF8, 0, receiverUsername, -1, wReceiverUsername, 64);
            
            if (wReceiverLen > 0 && wReceiverLen < 64) {
                ret = SQLPrepareW(hStmt, (SQLWCHAR*)L"SELECT UserID FROM Users WHERE Username=?", SQL_NTS);
                if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
                    SQLLEN usernameLen = SQL_NTS;
                    ret = SQLBindParameter(hStmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR,
                        50, 0, (SQLPOINTER)wReceiverUsername, 0, &usernameLen);
                    
                    if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
                        ret = SQLExecute(hStmt);
                        if (ret == SQL_SUCCESS || ret == SQL_SUCCESS_WITH_INFO) {
                            ret = SQLFetch(hStmt);
                            if (ret == SQL_SUCCESS) {
                                SQLGetData(hStmt, 1, SQL_C_LONG, &receiverUserId, sizeof(receiverUserId), NULL);
                            }
                        }
                    }
                }
            }
            SQLFreeHandle(SQL_HANDLE_STMT, hStmt);
        }
        LeaveCriticalSection(&m_csDB);
    }
    
    if (receiverUserId > 0) {
        SaveMessage(senderUserId, receiverUserId, message);
    }
    
    if (receiverUserId > 0 && receiverSocket != INVALID_SOCKET) {
        nlohmann::json msg = {
            {"action", "receive_message"},
            {"sender_id", senderUserId},
            {"sender", senderUsername},
            {"message", message}
        };
        SendJSON(receiverSocket, msg);
    }
}

int CChatServerDlg::SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize)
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

int CChatServerDlg::DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen)
{
    if (!buffer || bufferSize < 4 || !output || !outputLen) {
    return 0;
}

    unsigned long netLength;
    memcpy(&netLength, buffer, 4);
    int payloadLength = (int)ntohl(netLength);
    
    if (payloadLength < 0 || payloadLength > MAX_MESSAGE_SIZE) {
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

int CChatServerDlg::PeekPacketLength(const char* buffer, int bufferSize)
{
    if (!buffer || bufferSize < 4) {
        return 0;
    }
    
    unsigned long netLength;
    memcpy(&netLength, buffer, 4);
    int payloadLength = (int)ntohl(netLength);
    
    if (payloadLength < 0 || payloadLength > MAX_MESSAGE_SIZE) {
        return -1;
    }
    
    return 4 + payloadLength;
}

#define GET_BASE64_INDEX(c) \
    ((c) >= 'A' && (c) <= 'Z') ? ((c) - 'A') : \
    ((c) >= 'a' && (c) <= 'z') ? ((c) - 'a' + 26) : \
    ((c) >= '0' && (c) <= '9') ? ((c) - '0' + 52) : \
    ((c) == '+') ? 62 : \
    ((c) == '/') ? 63 : -1

static const char BASE64_CHARS[] = 
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int CChatServerDlg::Base64Encode(const unsigned char* data, int dataLen, char* output, int outputSize)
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

int CChatServerDlg::Base64Decode(const char* encoded, int encodedLen, unsigned char* output, int* outputLen)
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

bool CChatServerDlg::GenerateAESKey(unsigned char* key, int keyLen)
{
    if (!key || keyLen <= 0) {
        return false;
    }
    
    HCRYPTPROV hProv = NULL;
    
    if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        return false;
    }
    
    if (!CryptGenRandom(hProv, (DWORD)keyLen, key)) {
        CryptReleaseContext(hProv, 0);
        return false;
    }
    
    CryptReleaseContext(hProv, 0);
    return true;
}

bool CChatServerDlg::AESEncrypt(const unsigned char* data, int dataLen, unsigned char* output, int* outputLen, const unsigned char* key)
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
    
    // Set IV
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

bool CChatServerDlg::AESDecrypt(const unsigned char* encrypted, int encryptedLen, unsigned char* output, int* outputLen, const unsigned char* key)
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

void CChatServerDlg::StartEchoServer()
{
    m_echoListenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_echoListenSocket == INVALID_SOCKET) {
        return;
    }
    
    int opt = 1;
    setsockopt(m_echoListenSocket, SOL_SOCKET, SO_REUSEADDR, (char*)&opt, sizeof(opt));
    
    sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(ECHO_PORT);
    addr.sin_addr.s_addr = INADDR_ANY;
    
    if (bind(m_echoListenSocket, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        closesocket(m_echoListenSocket);
        m_echoListenSocket = INVALID_SOCKET;
        return;
    }
    
    if (listen(m_echoListenSocket, SOMAXCONN) == SOCKET_ERROR) {
        closesocket(m_echoListenSocket);
        m_echoListenSocket = INVALID_SOCKET;
        return;
    }
    
    m_hEchoListenThread = CreateThread(NULL, 0, EchoListenThread, this, 0, NULL);
}

DWORD WINAPI CChatServerDlg::EchoListenThread(LPVOID param)
{
    CChatServerDlg* pDlg = (CChatServerDlg*)param;
    
    while (pDlg->m_bRunning) {
        sockaddr_in clientAddr;
        int addrLen = sizeof(clientAddr);
        
        SOCKET clientSocket = accept(pDlg->m_echoListenSocket, (sockaddr*)&clientAddr, &addrLen);
        
        if (clientSocket == INVALID_SOCKET) {
            if (!pDlg->m_bRunning) break;
            continue;
        }
        
        CChatServerDlg::EchoClientThreadData* threadData = new CChatServerDlg::EchoClientThreadData();
        threadData->pDlg = pDlg;
        threadData->socket = clientSocket;
        threadData->addr = clientAddr;
        
        CreateThread(NULL, 0, EchoClientThread, threadData, 0, NULL);
    }
    
    return 0;
}

DWORD WINAPI CChatServerDlg::EchoClientThread(LPVOID param)
{
    CChatServerDlg::EchoClientThreadData* data = (CChatServerDlg::EchoClientThreadData*)param;
    CChatServerDlg* pDlg = data->pDlg;
    SOCKET clientSocket = data->socket;
    
    char buffer[BUFFER_SIZE];
    
    while (pDlg->m_bRunning) {
        int bytesReceived = recv(clientSocket, buffer, sizeof(buffer) - 1, 0);
        
        if (bytesReceived <= 0) {
            break;
        }
        
        buffer[bytesReceived] = '\0';
        
        int bytesSent = send(clientSocket, buffer, bytesReceived, 0);
        
        if (bytesSent <= 0) {
            break;
        }
    }
    
    closesocket(clientSocket);
    delete data;
    
    return 0;
}

bool CChatServerDlg::SendJSONEncrypted(SOCKET socket, const nlohmann::json& j, const unsigned char* key)
{
    try {
        std::string jsonStr = j.dump();
        
        unsigned char encrypted[BUFFER_SIZE * 2];
        int encryptedLen = 0;
        if (!AESEncrypt((const unsigned char*)jsonStr.c_str(), (int)jsonStr.length(), encrypted, &encryptedLen, key)) {
            return false;
        }
        
        char base64Output[BUFFER_SIZE * 3];
        int base64Len = Base64Encode(encrypted, encryptedLen, base64Output, sizeof(base64Output));
        if (base64Len <= 0) {
            return false;
        }
        
        char buffer[BUFFER_SIZE * 4];
        int serializedLen = SerializePacket(base64Output, base64Len, buffer, sizeof(buffer));
        
        if (serializedLen > 0) {
            int sent = send(socket, buffer, serializedLen, 0);
            return (sent == serializedLen);
        }
    } catch (...) {
        return false;
    }
    return false;
}

bool CChatServerDlg::ReceiveJSONEncrypted(SOCKET socket, nlohmann::json& j, const unsigned char* key, char* buffer, int bufferSize, int& bytesReceived)
{
    try {
        unsigned char encrypted[BUFFER_SIZE * 2];
        int encryptedLen = BUFFER_SIZE * 2;
        int base64Decoded = Base64Decode(buffer, bytesReceived, encrypted, &encryptedLen);
        if (base64Decoded <= 0 || encryptedLen <= 0) {
            return false;
        }
        
        unsigned char decrypted[BUFFER_SIZE * 2];
        int decryptedLen = BUFFER_SIZE * 2;
        if (!AESDecrypt(encrypted, encryptedLen, decrypted, &decryptedLen, key)) {
            return false;
        }
        
        decrypted[decryptedLen] = '\0';
        j = nlohmann::json::parse((char*)decrypted);
        return true;
    } catch (const std::exception& e) {
        return false;
    } catch (...) {
        return false;
    }
}