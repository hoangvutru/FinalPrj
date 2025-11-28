#pragma once
#include "afxdialogex.h"


// CRegisterDlg dialog

class CRegisterDlg : public CDialogEx
{
	DECLARE_DYNAMIC(CRegisterDlg)

public:
	CRegisterDlg(CWnd* pParent = nullptr);   // standard constructor
	virtual ~CRegisterDlg();

// Dialog Data
#ifdef AFX_DESIGN_TIME
	enum { IDD = IDD_REGISTER_DIALOG };
#endif

protected:
	virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV support

	DECLARE_MESSAGE_MAP()

public:
	CString m_strUsername;
	CString m_strPassword;
	CString m_strConfirmPassword;
	afx_msg void OnBnClickedSubmitBtn();
	afx_msg void OnEnChangeEditRegUsername();
	afx_msg void OnEnChangeEditRegPassword();
	afx_msg void OnEnChangeEditConfirm();
	
	// Packet serialization helpers
	int SerializePacket(const char* data, int dataLen, char* buffer, int bufferSize);
	int DeserializePacket(const char* buffer, int bufferSize, char* output, int* outputLen);
};
