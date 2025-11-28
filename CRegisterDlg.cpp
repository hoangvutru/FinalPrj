#include "pch.h"
#include "Chat_App.h"
#include "afxdialogex.h"
#include "CRegisterDlg.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include "third_party/json.hpp"
#pragma comment(lib, "ws2_32.lib")


IMPLEMENT_DYNAMIC(CRegisterDlg, CDialogEx)

CRegisterDlg::CRegisterDlg(CWnd* pParent)
	: CDialogEx(IDD_REGISTER_DIALOG, pParent)
	, m_strUsername(_T(""))
	, m_strPassword(_T(""))
	, m_strConfirmPassword(_T(""))
{

}

CRegisterDlg::~CRegisterDlg()
{
}

void CRegisterDlg::DoDataExchange(CDataExchange* pDX)
{
	CDialogEx::DoDataExchange(pDX);
	DDX_Text(pDX, IDC_EDIT_REG_USERNAME, m_strUsername);
	DDX_Text(pDX, IDC_EDIT_REG_PASSWORD, m_strPassword);
	DDX_Text(pDX, IDC_EDIT_CONFIRM_, m_strConfirmPassword);
}


BEGIN_MESSAGE_MAP(CRegisterDlg, CDialogEx)
	ON_BN_CLICKED(IDC_SUBMIT_BTN, &CRegisterDlg::OnBnClickedSubmitBtn)
	ON_EN_CHANGE(IDC_EDIT_REG_USERNAME, &CRegisterDlg::OnEnChangeEditRegUsername)
	ON_EN_CHANGE(IDC_EDIT_REG_PASSWORD, &CRegisterDlg::OnEnChangeEditRegPassword)
	ON_EN_CHANGE(IDC_EDIT_CONFIRM_, &CRegisterDlg::OnEnChangeEditConfirm)
END_MESSAGE_MAP()


void CRegisterDlg::OnBnClickedSubmitBtn()
{
    UpdateData(TRUE);
    HWND hUsernameEdit = ::GetDlgItem(m_hWnd, IDC_EDIT_REG_USERNAME);
    HWND hPasswordEdit = ::GetDlgItem(m_hWnd, IDC_EDIT_REG_PASSWORD);
    HWND hConfirmEdit = ::GetDlgItem(m_hWnd, IDC_EDIT_CONFIRM_);
    int usernameLen = ::GetWindowTextLength(hUsernameEdit);
    int passwordLen = ::GetWindowTextLength(hPasswordEdit);
    int confirmLen = ::GetWindowTextLength(hConfirmEdit);
    if (usernameLen == 0 || passwordLen == 0 || confirmLen == 0) {
        ::MessageBox(m_hWnd,
            _T("All fields are required!"),
            _T("Validation Error"),
            MB_OK | MB_ICONWARNING);
		return;
	}

	if (usernameLen < 3 || passwordLen < 6) {
        ::MessageBox(m_hWnd,
            _T("Username: min 3 chars\nPassword: min 6 chars"),
            _T("Validation Error"),
            MB_OK | MB_ICONWARNING);
		return;
	}

	TCHAR username[256] = { 0 };
    TCHAR password[256] = { 0 };
    TCHAR confirm[256] = { 0 };

    ::GetWindowText(hUsernameEdit, username, 256);
    ::GetWindowText(hPasswordEdit, password, 256);
    ::GetWindowText(hConfirmEdit, confirm, 256);
    if (lstrcmp(password, confirm) != 0) {
        ::MessageBox(m_hWnd,
            _T("Passwords do not match!"),
            _T("Validation Error"),
            MB_OK | MB_ICONWARNING);
        ::SetWindowText(hPasswordEdit, _T(""));
        ::SetWindowText(hConfirmEdit, _T(""));
        ::SetFocus(hPasswordEdit);
        return;
    }
	m_strUsername = username;
	m_strPassword = password;

	WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        ::MessageBox(m_hWnd, _T("Network initialization failed!"), _T("Error"), MB_OK | MB_ICONERROR);
        return;
    }

    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        WSACleanup();
        ::MessageBox(m_hWnd, _T("Failed to create socket!"), _T("Error"), MB_OK | MB_ICONERROR);
		return;
	}

	u_long mode = 1;
    ioctlsocket(sock, FIONBIO, &mode);

    sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(8036);
    InetPtonA(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (connect(sock, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        int error = WSAGetLastError();
        if (error == WSAEWOULDBLOCK) {
            fd_set writeSet;
            FD_ZERO(&writeSet);
            FD_SET(sock, &writeSet);
            timeval timeout;
            timeout.tv_sec = 3;
            timeout.tv_usec = 0;
            if (select(0, NULL, &writeSet, NULL, &timeout) <= 0) {
                closesocket(sock);
                WSACleanup();
                ::MessageBox(m_hWnd, _T("Cannot connect to server!\nPlease make sure the server is running."), 
                    _T("Connection Error"), MB_OK | MB_ICONERROR);
                return;
            }
            int optval;
            int optlen = sizeof(optval);
            if (getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&optval, &optlen) != 0 || optval != 0) {
                closesocket(sock);
                WSACleanup();
                ::MessageBox(m_hWnd, _T("Cannot connect to server!"), _T("Connection Error"), MB_OK | MB_ICONERROR);
                return;
            }
        } else {
            closesocket(sock);
            WSACleanup();
            ::MessageBox(m_hWnd, _T("Cannot connect to server!"), _T("Connection Error"), MB_OK | MB_ICONERROR);
            return;
		}
	}

	mode = 0;
	ioctlsocket(sock, FIONBIO, &mode);

	char usernameA[256];
	char passwordA[256];
	
#ifdef _UNICODE
    WideCharToMultiByte(CP_UTF8, 0, m_strUsername, -1, usernameA, 256, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, m_strPassword, -1, passwordA, 256, NULL, NULL);
#else
    strcpy_s(usernameA, 256, m_strUsername);
    strcpy_s(passwordA, 256, m_strPassword);
#endif
    
    try {
        nlohmann::json registerMsg = {
            {"action", "register"},
            {"username", usernameA},
            {"password", passwordA}
        };
        
        std::string jsonStr = registerMsg.dump();
        char sendBuffer[2048];
        int serializedLen = SerializePacket(jsonStr.c_str(), (int)jsonStr.length(), sendBuffer, sizeof(sendBuffer));
        
        if (serializedLen > 0) {
            int sent = send(sock, sendBuffer, serializedLen, 0);
            if (sent != serializedLen) {
                closesocket(sock);
                WSACleanup();
                ::MessageBox(m_hWnd, _T("Failed to send register request!"), _T("Error"), MB_OK | MB_ICONERROR);
                return;
            }
        } else {
            closesocket(sock);
            WSACleanup();
            ::MessageBox(m_hWnd, _T("Failed to serialize register request!"), _T("Error"), MB_OK | MB_ICONERROR);
            return;
        }
    } catch (...) {
        closesocket(sock);
        WSACleanup();
        ::MessageBox(m_hWnd, _T("Failed to create register request!"), _T("Error"), MB_OK | MB_ICONERROR);
        return;
    }

	char packetBuffer[2048] = { 0 };
    int packetBytesReceived = 0;
    int packetTotalLength = 0;
    fd_set readSet;
    timeval timeout;
    timeout.tv_sec = 5;
    timeout.tv_usec = 0;
    
    while (packetBytesReceived < 4) {
        FD_ZERO(&readSet);
        FD_SET(sock, &readSet);
        
        int selectResult = select(0, &readSet, NULL, NULL, &timeout);
        if (selectResult <= 0) {
            closesocket(sock);
            WSACleanup();
            ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
            return;
        }
        
        int bytes = recv(sock, packetBuffer + packetBytesReceived, 4 - packetBytesReceived, 0);
        if (bytes <= 0) {
            closesocket(sock);
            WSACleanup();
            ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
            return;
        }
        
        packetBytesReceived += bytes;
    }
    
    unsigned long netLength;
    memcpy(&netLength, packetBuffer, 4);
    packetTotalLength = (int)ntohl(netLength);
    
    if (packetTotalLength < 0 || packetTotalLength > 10000) {
        closesocket(sock);
        WSACleanup();
        ::MessageBox(m_hWnd, _T("Invalid response from server!"), _T("Error"), MB_OK | MB_ICONERROR);
        return;
    }
    
    while (packetBytesReceived < 4 + packetTotalLength) {
        FD_ZERO(&readSet);
        FD_SET(sock, &readSet);
        
        timeout.tv_sec = 2;
        timeout.tv_usec = 0;
        
        int selectResult = select(0, &readSet, NULL, NULL, &timeout);
        if (selectResult <= 0) {
            closesocket(sock);
            WSACleanup();
            ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
            return;
        }
        
        int remaining = (4 + packetTotalLength) - packetBytesReceived;
        int bytes = recv(sock, packetBuffer + packetBytesReceived, remaining, 0);
        if (bytes <= 0) {
            closesocket(sock);
            WSACleanup();
            ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
            return;
        }
        
        packetBytesReceived += bytes;
    }
    
    char payloadBuffer[2048];
    int payloadLen = sizeof(payloadBuffer);
    int readBytes = DeserializePacket(packetBuffer, packetBytesReceived, payloadBuffer, &payloadLen);
    
    if (readBytes > 0 && payloadLen > 0) {
        try {
            std::string jsonStr(payloadBuffer, payloadLen);
            nlohmann::json j = nlohmann::json::parse(jsonStr);
            
            std::string action = j.value("action", "");
            
            if (action == "welcome") {
                packetBytesReceived = 0;
                packetTotalLength = 0;
                timeout.tv_sec = 5;
                timeout.tv_usec = 0;
                
                while (packetBytesReceived < 4) {
                    FD_ZERO(&readSet);
                    FD_SET(sock, &readSet);
                    
                    int selectResult = select(0, &readSet, NULL, NULL, &timeout);
                    if (selectResult <= 0) {
                        closesocket(sock);
                        WSACleanup();
                        ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
                        return;
                    }
                    
                    int bytes = recv(sock, packetBuffer + packetBytesReceived, 4 - packetBytesReceived, 0);
                    if (bytes <= 0) {
                        closesocket(sock);
                        WSACleanup();
                        ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
                        return;
                    }
                    
                    packetBytesReceived += bytes;
                }
                
                memcpy(&netLength, packetBuffer, 4);
                packetTotalLength = (int)ntohl(netLength);
                
                if (packetTotalLength < 0 || packetTotalLength > 10000) {
                    closesocket(sock);
                    WSACleanup();
                    ::MessageBox(m_hWnd, _T("Invalid response from server!"), _T("Error"), MB_OK | MB_ICONERROR);
                    return;
                }
                
                while (packetBytesReceived < 4 + packetTotalLength) {
                    FD_ZERO(&readSet);
                    FD_SET(sock, &readSet);
                    
                    timeout.tv_sec = 2;
                    timeout.tv_usec = 0;
                    
                    int selectResult = select(0, &readSet, NULL, NULL, &timeout);
                    if (selectResult <= 0) {
                        closesocket(sock);
                        WSACleanup();
                        ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
                        return;
                    }
                    
                    int remaining = (4 + packetTotalLength) - packetBytesReceived;
                    int bytes = recv(sock, packetBuffer + packetBytesReceived, remaining, 0);
                    if (bytes <= 0) {
                        closesocket(sock);
                        WSACleanup();
                        ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
                        return;
                    }
                    
                    packetBytesReceived += bytes;
                }
                
                payloadLen = sizeof(payloadBuffer);
                readBytes = DeserializePacket(packetBuffer, packetBytesReceived, payloadBuffer, &payloadLen);
                
                if (readBytes > 0 && payloadLen > 0) {
                    jsonStr = std::string(payloadBuffer, payloadLen);
                    j = nlohmann::json::parse(jsonStr);
                    action = j.value("action", "");
                }
            }
            
            if (action == "register_response") {
                bool success = j.value("success", false);
                
                closesocket(sock);
                WSACleanup();
                
                if (success) {
                    ::MessageBox(m_hWnd,
                        _T("Registration successful!\nYou can now login."),
                        _T("Success"),
                        MB_OK | MB_ICONINFORMATION);
                    EndDialog(IDOK);
                } else {
                    ::MessageBox(m_hWnd,
                        _T("Registration failed!\nUsername may already exist."),
                        _T("Registration Error"),
                        MB_OK | MB_ICONERROR);
                }
                return;
            }
        } catch (...) {
        }
    }
    
    closesocket(sock);
    WSACleanup();
    ::MessageBox(m_hWnd, _T("Registration timeout or server error!"), _T("Error"), MB_OK | MB_ICONERROR);
}

void CRegisterDlg::OnEnChangeEditRegUsername()
{
}

void CRegisterDlg::OnEnChangeEditRegPassword()
{
}

void CRegisterDlg::OnEnChangeEditConfirm()
{
}

int CRegisterDlg::SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize)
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

int CRegisterDlg::DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen)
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
        return -1;
    }
    
    memcpy(output, buffer + 4, payloadLength);
    *outputLen = payloadLength;
    return 4 + payloadLength;
}
