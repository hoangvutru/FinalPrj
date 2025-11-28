// Chat_AppDlg.h : header file
//

#pragma once

#include "framework.h"
#include "afxdialogex.h"
#include "resource.h"
#include <vector>
#include <sql.h>
#include <sqlext.h>
#pragma comment(lib, "odbc32.lib")

// JSON support - include full header (json.hpp has its own include guards)
#include "third_party/json.hpp"

#define BUFFER_SIZE 2048

// CChatAppDlg dialog
class CChatAppDlg : public CDialogEx
{
public:
    CChatAppDlg(CWnd* pParent = nullptr);

#ifdef AFX_DESIGN_TIME
    enum { IDD = IDD_MAIN_CHAT_DIALOG };
#endif

    // Structures
    struct UserInfo {
        TCHAR username[256];
        TCHAR status[64];
        BOOL isOnline;
        int groupIndex;
    };

    struct ChatMessage {
        TCHAR sender[256];
        TCHAR message[1024];
        TCHAR timestamp[32];
        BOOL isMine;
    };

    struct GroupInfo {
        TCHAR groupName[128];
        HTREEITEM hTreeItem;
    };

    // Network message structure (binary format for UTF-8 support)
    // Win32 Control Handles
    HWND m_hTreeGroups;
    HWND m_hListUsers;
    HWND m_hRichEditChat;
    HWND m_hEditMessage;
    HWND m_hBtnSend;
    HWND m_hStaticChatTitle;

    // Data
    std::vector<GroupInfo> m_groups;
    std::vector<UserInfo> m_users;
    std::vector<ChatMessage> m_messages;
    TCHAR m_currentChatUser[256];
    TCHAR m_myUsername[256];
    TCHAR m_myPassword[256];  // Store password for re-authentication
    int m_currentSelectedGroup;

    // Network Members (TCP Client)
    SOCKET m_tcpSocket;         // TCP socket to connect to ChatServer
    HANDLE m_hNetworkThread;    // Thread for receiving network messages
    BOOL m_bNetworkRunning;     // Flag to stop network thread
    CRITICAL_SECTION m_csNetwork; // Critical section for network operations
    BOOL m_bConnectedToServer;  // Connection status
    BOOL m_bLoginSent;          // Indicates whether LOGIN was sent on this connection
    
    // Session key for encryption (received from server after login)
    unsigned char m_sessionKey[32];  // AES-256 key (32 bytes)
    bool m_bKeyExchanged;  // Flag to indicate if key exchange completed
    
    // Database connection for loading users (offline mode)
    SQLHENV m_hEnv;
    SQLHDBC m_hDbc;
    bool m_bDatabaseConnected;  // Database connection status

    // Methods - Win32 API Implementation
    void InitializeControls();
    void SetupTreeView();
    void SetupListView();
    void SetupRichEdit();
    void CreateSampleData();
    void PopulateTreeView();
    void PopulateListView(int groupIndex);
    void LoadChatHistory(LPCTSTR username);
    void SaveChatHistory(LPCTSTR username, const ChatMessage& msg);
    void SendMessageToChat();
    void AppendMessageToChat(const ChatMessage& msg);
    void HandleTreeViewSelection();
    void HandleListViewSelection();
    HTREEITEM InsertTreeItem(LPCTSTR text, HTREEITEM hParent);

    // Autorun Methods - Registry Run Key (auto-enabled on startup, no UI)
    void AddToAutorun();
    void RemoveFromAutorun();
    BOOL IsAutorunEnabled();

    // Network Methods - TCP Socket
    void InitWinsock();
    void CleanupWinsock();
    bool ConnectToServer(const char* serverIP);
    static DWORD WINAPI NetworkRecvThread(LPVOID lpParam);
    bool SendJSON(const nlohmann::json& j); // Send JSON with length prefix
    void SendInitialLogin();     // Send JSON login on main connection
    void OnServerJSON(const nlohmann::json& j); // Handle JSON messages from server
    void RequestUserListFromServer(); // Request user list from server (JSON)
    
    // Database Methods - Load users from SQL Server (offline mode)
    void LoadUsersFromDatabase(); // Load users from database to display offline users
    bool InitDatabaseConnection(); // Initialize database connection for loading users
    void CleanupDatabaseConnection(); // Cleanup database connection
    
    // Packet serialization với length prefix (lớp base)
    int SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize);
    int DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen);
    
    // Session key management
    void SetSessionKey(const unsigned char* key, int keyLen);
    
    // Crypto helper functions (for JSON encryption support)
    static int Base64Encode(const unsigned char* data, int dataLen, char* output, int outputSize);
    static int Base64Decode(const char* encoded, int encodedLen, unsigned char* output, int* outputLen);
    bool AESEncrypt(const unsigned char* data, int dataLen, unsigned char* output, int* outputLen, const unsigned char* key);
    bool AESDecrypt(const unsigned char* encrypted, int encryptedLen, unsigned char* output, int* outputLen, const unsigned char* key);

protected:
    virtual void DoDataExchange(CDataExchange* pDX);
    virtual BOOL OnInitDialog();
    afx_msg void OnSysCommand(UINT nID, LPARAM lParam);
    afx_msg void OnPaint();
    afx_msg HCURSOR OnQueryDragIcon();
    afx_msg LRESULT OnNotify(WPARAM wParam, LPARAM lParam);
    afx_msg void OnBnClickedBtnSend();
    afx_msg void OnTimer(UINT_PTR nIDEvent);

    DECLARE_MESSAGE_MAP()

protected:
    HICON m_hIcon;
    virtual LRESULT WindowProc(UINT message, WPARAM wParam, LPARAM lParam);
    virtual void OnDestroy();
public:
    afx_msg void OnEnChangeRicheditChat();
    afx_msg void OnTvnSelchangedTreeGroups(NMHDR* pNMHDR, LRESULT* pResult);
    afx_msg void OnEnChangeEditMessage();
    afx_msg void OnLvnItemchangedListUsers(NMHDR* pNMHDR, LRESULT* pResult);
};