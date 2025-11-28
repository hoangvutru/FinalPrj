#include "pch.h"
#include "Chat_App.h"
#include "afxdialogex.h"
#include "CLoginDlg.h"
#include "CRegisterDlg.h"
#include <ws2tcpip.h>
#include <string>
#include "third_party/json.hpp"

IMPLEMENT_DYNAMIC(CLoginDlg, CDialogEx)

CLoginDlg::CLoginDlg(CWnd* pParent)
	: CDialogEx(IDD_LOGIN_DIALOG, pParent)
	, m_strUsername(_T(""))
	, m_strPassword(_T(""))
	, m_tcpSocket(INVALID_SOCKET)
	, m_bWinsockInitialized(false)
	, m_bKeyExchanged(false)
{
	memset(m_sessionKey, 0, sizeof(m_sessionKey));
	WSADATA wsa;
	if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
		m_bWinsockInitialized = true;
	}
}

CLoginDlg::~CLoginDlg()
{
	if (m_tcpSocket != INVALID_SOCKET) {
		closesocket(m_tcpSocket);
		m_tcpSocket = INVALID_SOCKET;
	}
	CleanupWinsock();
}

void CLoginDlg::DoDataExchange(CDataExchange* pDX)
{
	CDialogEx::DoDataExchange(pDX);
	DDX_Text(pDX, IDC_EDIT_USERNAME, m_strUsername);
	DDX_Text(pDX, IDC_EDIT_PASSWORD, m_strPassword);
}


BEGIN_MESSAGE_MAP(CLoginDlg, CDialogEx)
	ON_BN_CLICKED(IDC_LOGIN_BTN, &CLoginDlg::OnBnClickedLoginBtn)
	ON_BN_CLICKED(IDC_REGISTER_BTN, &CLoginDlg::OnBnClickedRegisterBtn)
END_MESSAGE_MAP()


bool CLoginDlg::ConnectToServer(const char* serverIP)
{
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

	return true;
}

void CLoginDlg::CleanupWinsock()
{
	if (m_bWinsockInitialized) {
		WSACleanup();
		m_bWinsockInitialized = false;
	}
}

int CLoginDlg::SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize)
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

int CLoginDlg::DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen)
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

#define GET_BASE64_INDEX(c) \
    ((c) >= 'A' && (c) <= 'Z') ? ((c) - 'A') : \
    ((c) >= 'a' && (c) <= 'z') ? ((c) - 'a' + 26) : \
    ((c) >= '0' && (c) <= '9') ? ((c) - '0' + 52) : \
    ((c) == '+') ? 62 : \
    ((c) == '/') ? 63 : -1

static int Base64DecodeHelper(const char* encoded, int encodedLen, unsigned char* output, int* outputLen)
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

bool CLoginDlg::PerformKeyExchange()
{
	if (m_tcpSocket == INVALID_SOCKET) {
		return false;
	}

	try {
		nlohmann::json keyExchangeMsg = {
			{"action", "key_exchange"}
		};
		
		std::string jsonStr = keyExchangeMsg.dump();
		char buffer[2048];
		int serializedLen = SerializePacket(jsonStr.c_str(), (int)jsonStr.length(), buffer, sizeof(buffer));
		
		if (serializedLen <= 0) {
			return false;
		}
		
		int sent = send(m_tcpSocket, buffer, serializedLen, 0);
		if (sent != serializedLen) {
			return false;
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
			FD_SET(m_tcpSocket, &readSet);
			
			int selectResult = select(0, &readSet, NULL, NULL, &timeout);
			if (selectResult <= 0) {
				return false;
			}
			
			int bytes = recv(m_tcpSocket, packetBuffer + packetBytesReceived, 4 - packetBytesReceived, 0);
			if (bytes <= 0) {
				return false;
			}
			
			packetBytesReceived += bytes;
		}
		
		unsigned long netLength;
		memcpy(&netLength, packetBuffer, 4);
		packetTotalLength = (int)ntohl(netLength);
		
		if (packetTotalLength < 0 || packetTotalLength > 10000) {
			return false;
		}
		
		while (packetBytesReceived < 4 + packetTotalLength) {
			FD_ZERO(&readSet);
			FD_SET(m_tcpSocket, &readSet);
			
			timeout.tv_sec = 2;
			timeout.tv_usec = 0;
			
			int selectResult = select(0, &readSet, NULL, NULL, &timeout);
			if (selectResult <= 0) {
				return false;
			}
			
			int remaining = (4 + packetTotalLength) - packetBytesReceived;
			int bytes = recv(m_tcpSocket, packetBuffer + packetBytesReceived, remaining, 0);
			if (bytes <= 0) {
				return false;
			}
			
			packetBytesReceived += bytes;
		}
		
		char payloadBuffer[2048];
		int payloadLen = sizeof(payloadBuffer);
		int readBytes = DeserializePacket(packetBuffer, packetBytesReceived, payloadBuffer, &payloadLen);
		
		if (readBytes > 0 && payloadLen > 0) {
			payloadBuffer[payloadLen] = '\0';
			
			try {
				std::string jsonStr(payloadBuffer, payloadLen);
				nlohmann::json j = nlohmann::json::parse(jsonStr);
				
				std::string action = j.value("action", "");
				
				if (action == "key_exchange_response") {
					bool success = j.value("success", false);
					if (success) {
						std::string keyBase64 = j.value("key", "");
						if (!keyBase64.empty()) {
							unsigned char decodedKey[64];
							int decodedLen = sizeof(decodedKey);
							if (Base64DecodeHelper(keyBase64.c_str(), (int)keyBase64.length(), decodedKey, &decodedLen) > 0) {
								if (decodedLen == 32) {
									memcpy(m_sessionKey, decodedKey, 32);
									m_bKeyExchanged = true;
									return true;
								}
							}
						}
					}
				}
			} catch (const std::exception& e) {
				return false;
			} catch (...) {
				return false;
			}
		}
	} catch (...) {
		return false;
	}
	
	return false;
}

bool CLoginDlg::SendLoginRequest(const char* username, const char* password)
{
	if (m_tcpSocket == INVALID_SOCKET) {
		return false;
	}

	try {
		nlohmann::json loginMsg = {
			{"action", "login"},
			{"username", username},
			{"password", password}
		};
		
		std::string jsonStr = loginMsg.dump();
		char buffer[2048];
		int serializedLen = SerializePacket(jsonStr.c_str(), (int)jsonStr.length(), buffer, sizeof(buffer));
		
		if (serializedLen > 0) {
			int sent = send(m_tcpSocket, buffer, serializedLen, 0);
			return (sent == serializedLen);
		}
	} catch (...) {
		return false;
	}
	
	return false;
}

bool CLoginDlg::ReceiveLoginResponse()
{
	if (m_tcpSocket == INVALID_SOCKET) {
		return false;
	}

	fd_set readSet;
	timeval timeout;
	timeout.tv_sec = 10;
	timeout.tv_usec = 0;

	bool loginSuccess = false;
	
	for (int attempt = 0; attempt < 2; attempt++) {
		char packetBuffer[4096] = { 0 };
		int packetBytesReceived = 0;
		
		while (packetBytesReceived < 4) {
			FD_ZERO(&readSet);
			FD_SET(m_tcpSocket, &readSet);
			
			int selectResult = select(0, &readSet, NULL, NULL, &timeout);
			if (selectResult <= 0) {
				return false;
			}
			
			int bytes = recv(m_tcpSocket, packetBuffer + packetBytesReceived, 4 - packetBytesReceived, 0);
			if (bytes <= 0) {
				return false;
			}
			packetBytesReceived += bytes;
		}
		
		unsigned long netLength;
		memcpy(&netLength, packetBuffer, 4);
		int payloadLength = (int)ntohl(netLength);
		
		if (payloadLength <= 0 || payloadLength > 4000) {
			return false;
		}
		
		while (packetBytesReceived < 4 + payloadLength) {
			FD_ZERO(&readSet);
			FD_SET(m_tcpSocket, &readSet);
			timeout.tv_sec = 5;
			timeout.tv_usec = 0;
			
			int selectResult = select(0, &readSet, NULL, NULL, &timeout);
			if (selectResult <= 0) {
				return false;
			}
			
			int remaining = (4 + payloadLength) - packetBytesReceived;
			int bytes = recv(m_tcpSocket, packetBuffer + packetBytesReceived, remaining, 0);
			if (bytes <= 0) {
				return false;
			}
			packetBytesReceived += bytes;
		}
		
		try {
			std::string jsonStr(packetBuffer + 4, payloadLength);
			nlohmann::json j = nlohmann::json::parse(jsonStr);
			
			std::string action = j.value("action", "");
			
			if (action == "login_response") {
				bool success = j.value("success", false);
				if (success) {
					if (j.contains("session_key")) {
						std::string keyBase64 = j.value("session_key", "");
						if (!keyBase64.empty()) {
							unsigned char decodedKey[64];
							int decodedLen = sizeof(decodedKey);
							if (Base64DecodeHelper(keyBase64.c_str(), (int)keyBase64.length(), decodedKey, &decodedLen) > 0) {
								if (decodedLen == 32) {
									memcpy(m_sessionKey, decodedKey, 32);
									m_bKeyExchanged = true;
								}
							}
						}
					}
				}
				loginSuccess = success;
				continue;
			}
			
			if (action == "users") {
				continue;
			}
			
			if (loginSuccess) {
				return true;
			}
			return false;
			
		} catch (...) {
			if (loginSuccess) {
				return true;
			}
			return false;
		}
	}
	
	return loginSuccess;
}

void CLoginDlg::OnBnClickedLoginBtn()
{
    UpdateData(TRUE);
    if (m_strUsername.IsEmpty() || m_strPassword.IsEmpty()) {
        ::MessageBox(m_hWnd, _T("Missing info!"), _T("Error"), MB_OK | MB_ICONWARNING);
        return;
    }
    if (m_strUsername.GetLength() < 3 || m_strPassword.GetLength() < 3) {
        ::MessageBox(m_hWnd, _T("At least 3 chars"), _T("Error"), MB_OK | MB_ICONWARNING);
		return;
	}

	if (!m_bWinsockInitialized) {
		::MessageBox(m_hWnd, _T("Network initialization failed!"), _T("Error"), MB_OK | MB_ICONERROR);
		return;
	}

	char usernameA[256];
	char passwordA[256];
	
#ifdef _UNICODE
	WideCharToMultiByte(CP_UTF8, 0, m_strUsername, -1, usernameA, 256, NULL, NULL);
	WideCharToMultiByte(CP_UTF8, 0, m_strPassword, -1, passwordA, 256, NULL, NULL);
#else
	strcpy_s(usernameA, 256, m_strUsername);
	strcpy_s(passwordA, 256, m_strPassword);
#endif

	if (!ConnectToServer("127.0.0.1")) {
		::MessageBox(m_hWnd, _T("Cannot connect to server!\nPlease make sure the server is running."), 
			_T("Connection Error"), MB_OK | MB_ICONERROR);
		return;
	}

	if (!SendLoginRequest(usernameA, passwordA)) {
		closesocket(m_tcpSocket);
		m_tcpSocket = INVALID_SOCKET;
		::MessageBox(m_hWnd, _T("Failed to send login request!"), _T("Error"), MB_OK | MB_ICONERROR);
		return;
	}

	bool loginSuccess = ReceiveLoginResponse();
	
	closesocket(m_tcpSocket);
	m_tcpSocket = INVALID_SOCKET;

	if (loginSuccess) {
        ::MessageBox(m_hWnd, _T("Login success"), _T("Success"), MB_OK | MB_ICONINFORMATION);
        EndDialog(IDOK);
    }
    else {
        ::MessageBox(m_hWnd, _T("Username or Password incorrect"), _T("Login Fail"), MB_OK | MB_ICONERROR);
        m_strPassword.Empty();
        UpdateData(FALSE);
		GetDlgItem(IDC_EDIT_PASSWORD)->SetFocus();
    }
}

void CLoginDlg::OnBnClickedRegisterBtn()
{
    CRegisterDlg registerDlg;
    INT_PTR result = registerDlg.DoModal();

    if (result == IDOK)
    {
        ::MessageBox(m_hWnd, _T("Register complete, try Login"),
            _T("Register done"), MB_OK | MB_ICONINFORMATION);

        m_strUsername = registerDlg.m_strUsername;
        m_strPassword.Empty();
        UpdateData(FALSE);
        GetDlgItem(IDC_EDIT_PASSWORD)->SetFocus();
    }
}

void CLoginDlg::OnOK()
{
    OnBnClickedLoginBtn();
}

bool CLoginDlg::GetSessionKey(unsigned char* key, int keyLen) const
{
    if (!m_bKeyExchanged || keyLen < 32) {
        return false;
    }
    memcpy(key, m_sessionKey, 32);
    return true;
}
