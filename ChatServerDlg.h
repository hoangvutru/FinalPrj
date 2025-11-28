#pragma once

// Windows headers first
#include <windows.h>

// Winsock2 headers (needed for SOCKET, sockaddr_in in ClientInfo)
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")

// SQL/ODBC headers
#include <sql.h>
#include <sqlext.h>
#pragma comment(lib, "odbc32.lib")

// STL
#include <string>

// JSON support
#include "third_party/json.hpp"

// using json = nlohmann::json; // Commented out to avoid ambiguity, use nlohmann::json directly

#define TCP_PORT 8036
#define UDP_PORT 9036
#define ECHO_PORT 9999
#define BUFFER_SIZE 2048
#define MAX_CLIENTS 100
#define AES_KEY_LENGTH 32
#define MAX_MESSAGE_SIZE 8192
#define APP_NAME "ChatServer"

struct ClientInfo {
    SOCKET socket;
    sockaddr_in addr;
    HANDLE hThread;
    int clientId;         
    bool active;
    char username[64];  // Username of authenticated user
    int userId;  // Database user ID
    unsigned char sessionKey[AES_KEY_LENGTH];  // AES session key for encryption
    bool keyExchanged;  // Flag to indicate if key exchange completed
};

class CChatServerDlg
{
public:
    CChatServerDlg();
    virtual ~CChatServerDlg();
    
    // Service functions (public for ChatServer.cpp to call)
    void ServiceStartCore();
    void ServiceStopCore();

private:
    // Member variables
    SOCKET m_tcpListenSocket;
    SOCKET m_udpSocket;
    SOCKET m_echoListenSocket;
    ClientInfo m_clients[MAX_CLIENTS];  // Array instead of vector
    CRITICAL_SECTION m_csClients;
    HANDLE m_hTcpListenThread;
    HANDLE m_hUdpRecvThread;
    HANDLE m_hEchoListenThread;
    volatile bool m_bRunning;
    
    int m_nextClientId;
    int m_clientCount;  // Track number of active clients
    
    // Database connection handles
    SQLHENV m_hEnv;
    SQLHDBC m_hDbc;
    bool m_bDatabaseConnected;
    CRITICAL_SECTION m_csDB;
    
    // Network functions
    void InitWinsock();
    void Cleanup();
    void StartTcpServer();
    void StartUdp();
    void StartEchoServer();
    void BroadcastTcp(const char* msg, int senderId);
    void BroadcastUdp(const char* msg, int senderId);
    
    // Database functions
    void InitDatabase();
    void TestDatabaseConnection();
    void CleanupDatabase();
    bool RegisterUser(const char* username, const char* password);
    int AuthenticateUser(const char* username, const char* password);
    void UpdateUserOnlineStatus(int userId, bool isOnline);
    void ResetAllUsersOffline();
    void SaveMessage(int senderId, int receiverId, const char* message);
    bool HashPassword(const char* password, char* hashHex, int hashHexSize);
    void LogSqlError(SQLSMALLINT handleType, SQLHANDLE handle, const wchar_t* context);
    void LogToFile(const char* message);  // Log to file for debugging
    
    // Packet serialization
    int SerializePacket(const unsigned char* data, int dataLen, char* buffer, int bufferSize);
    int SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize);  // Overload for char*
    int DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen);
    int PeekPacketLength(const char* buffer, int bufferSize);
    
    // Crypto helper functions (for future JSON encryption support)
    static bool GenerateAESKey(unsigned char* key, int keyLen);
    static int Base64Encode(const unsigned char* data, int dataLen, char* output, int outputSize);
    static int Base64Decode(const char* encoded, int encodedLen, unsigned char* output, int* outputLen);
    bool AESEncrypt(const unsigned char* data, int dataLen, unsigned char* output, int* outputLen, const unsigned char* key);
    bool AESDecrypt(const unsigned char* encrypted, int encryptedLen, unsigned char* output, int* outputLen, const unsigned char* key);
    
    // JSON protocol helpers
    bool SendJSON(SOCKET socket, const nlohmann::json& j);
    bool SendJSONEncrypted(SOCKET socket, const nlohmann::json& j, const unsigned char* key);  // Send JSON with Base64/AES encryption
    bool ReceiveJSONEncrypted(SOCKET socket, nlohmann::json& j, const unsigned char* key, char* buffer, int bufferSize, int& bytesReceived);  // Receive and decrypt JSON
    void HandleClientJSON(SOCKET socket, const nlohmann::json& j, int clientId, int& userId, bool& authenticated, char* username);
    void SendLoginResponse(SOCKET socket, bool success, int userId, const unsigned char* sessionKey = nullptr);
    void SendRegisterResponse(SOCKET socket, bool success);
    void SendUserList(SOCKET socket);
    void BroadcastUserList();
    void BroadcastUserListExcluding(SOCKET excludeSocket);
    void SendMessageToReceiver(SOCKET senderSocket, int senderUserId, const char* receiverUsername, const char* message);
    
    // Thread functions
    static DWORD WINAPI TcpListenThread(LPVOID param);
    static DWORD WINAPI TcpClientThread(LPVOID param);
    static DWORD WINAPI EchoListenThread(LPVOID param);
    static DWORD WINAPI EchoClientThread(LPVOID param);
    static DWORD WINAPI UdpRecvThread(LPVOID param);
    
    // Struct để truyền thông tin client vào thread
    struct ClientThreadData {
        CChatServerDlg* pDlg;
        SOCKET socket;
        int clientId;
    };
    
    // Struct để truyền thông tin echo client vào thread
    struct EchoClientThreadData {
        CChatServerDlg* pDlg;
        SOCKET socket;
        sockaddr_in addr;
    };
};
