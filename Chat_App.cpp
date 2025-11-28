// Chat_App.cpp : Defines the class behaviors for the application.
//
#include "pch.h"
#include "framework.h"
#include "Chat_App.h"
#include "Chat_AppDlg.h"
#include "CLoginDlg.h" 

#ifdef _DEBUG
#define new DEBUG_NEW
#endif


BEGIN_MESSAGE_MAP(CChatAppApp, CWinApp)
	ON_COMMAND(ID_HELP, &CWinApp::OnHelp)
END_MESSAGE_MAP()

CChatAppApp::CChatAppApp()
{
	m_dwRestartManagerSupportFlags = AFX_RESTART_MANAGER_SUPPORT_RESTART;
}
CChatAppApp theApp;


BOOL CChatAppApp::InitInstance()
{
	INITCOMMONCONTROLSEX InitCtrls;
	InitCtrls.dwSize = sizeof(InitCtrls);
	InitCtrls.dwICC = ICC_WIN95_CLASSES | ICC_TREEVIEW_CLASSES | ICC_LISTVIEW_CLASSES;
	InitCommonControlsEx(&InitCtrls);

	CWinApp::InitInstance();
	AfxEnableControlContainer();
	AfxInitRichEdit2();

	CShellManager* pShellManager = new CShellManager;
	CMFCVisualManager::SetDefaultManager(RUNTIME_CLASS(CMFCVisualManagerWindows));

	SetRegistryKey(_T("Local AppWizard-Generated Applications"));
	CLoginDlg loginDlg;
	if (loginDlg.DoModal() != IDOK)
	{
		if (pShellManager != nullptr)
			delete pShellManager;
		return FALSE;
	}

	CChatAppDlg dlg;
	_tcsncpy_s(dlg.m_myUsername, _countof(dlg.m_myUsername), loginDlg.m_strUsername, _TRUNCATE);
	_tcsncpy_s(dlg.m_myPassword, _countof(dlg.m_myPassword), loginDlg.m_strPassword, _TRUNCATE);  // Store password
	
	// Transfer session key from login dialog to main dialog
	unsigned char sessionKey[32];
	if (loginDlg.GetSessionKey(sessionKey, 32)) {
		dlg.SetSessionKey(sessionKey, 32);
	}
	
	::SetWindowText(dlg.m_hWnd, _T("Chat Server"));
	m_pMainWnd = &dlg;
	INT_PTR nResponse = dlg.DoModal();

	if (nResponse == IDOK)
	{
	
	}
	else if (nResponse == IDCANCEL)
	{
		
	}
	else if (nResponse == -1)
	{
		TRACE(traceAppMsg, 0, "Warning: dialog creation failed\n");
	}

	if (pShellManager != nullptr)
		delete pShellManager;

#if !defined(_AFXDLL) && !defined(_AFX_NO_MFC_CONTROLS_IN_DIALOGS)
	ControlBarCleanUp();
#endif

	return FALSE;
}