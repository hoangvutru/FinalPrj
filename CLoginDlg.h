#pragma once
#include "afxdialogex.h"
#include <winsock2.h>
#pragma comment(lib, "ws2_32.lib")

// CLoginDlg dialog

class CLoginDlg : public CDialogEx
{
	DECLARE_DYNAMIC(CLoginDlg)

public:
	CLoginDlg(CWnd* pParent = nullptr);   // standard constructor
	virtual ~CLoginDlg();

// Dialog Data
#ifdef AFX_DESIGN_TIME
	enum { IDD = IDD_LOGIN_DIALOG };
#endif

protected:
	virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV support

	DECLARE_MESSAGE_MAP()
public:
	CString m_strUsername;
	CString m_strPassword;

	// Network authentication
	bool ConnectToServer(const char* serverIP);
	void CleanupWinsock();
	bool PerformKeyExchange();  // Send key_exchange request and receive session key
	bool SendLoginRequest(const char* username, const char* password);
	bool ReceiveLoginResponse();
	
	// Packet serialization helpers
	int SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize);
	int DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen);
	
	// Get session key (for passing to main dialog)
	bool GetSessionKey(unsigned char* key, int keyLen) const;

private:
	SOCKET m_tcpSocket;
	bool m_bWinsockInitialized;
	unsigned char m_sessionKey[32];  // AES-256 key (32 bytes)
	bool m_bKeyExchanged;  // Flag to indicate if key exchange completed

	afx_msg void OnBnClickedLoginBtn();
	afx_msg void OnBnClickedRegisterBtn();
	
protected:
	virtual void OnOK() override;  // Handle Enter key press
};
