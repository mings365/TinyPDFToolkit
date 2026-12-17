// Native component integration test: creates only its own hidden window and disposable output.
#define NOMINMAX
#include "../src/ui.h"
#include <filesystem>
#include <iostream>
using namespace toolkit;
using namespace toolkit::ui;
#include <chrono>

int wmain(int argc,wchar_t** argv){
    try {
        if(argc!=4)throw std::runtime_error("ui_selftest <fixture.pdf> <new-output.pdf> <encrypted.pdf>");
        if(std::filesystem::exists(argv[2]))throw std::runtime_error("Output must be a new disposable path");
        language=1;
        CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES|ICC_TAB_CLASSES};InitCommonControlsEx(&cc);
        HINSTANCE instance=GetModuleHandleW(nullptr);WNDCLASSEXW wc{sizeof(wc)};wc.hInstance=instance;wc.lpfnWndProc=procedure;
        wc.lpszClassName=L"PDFToolkitHiddenUiTest";RegisterClassExW(&wc);
        HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"PDF Toolkit test",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,0,0,1060,850,nullptr,nullptr,instance,nullptr);
        if(!hwnd)throw std::runtime_error("Cannot create native test window");
        auto require=[](bool ok,const char* what){if(!ok)throw std::runtime_error(what);};
        // Engine callbacks run synchronously here. Use disposable files to force a
        // change after planning without racing the worker or relying on timing.
        {
            namespace fs=std::filesystem;
            auto work=fs::path(argv[2]).parent_path()/L"engine";
            fs::create_directories(work);
            auto first=work/L"first.pdf",later=work/L"later.pdf";
            fs::copy_file(argv[1],first);fs::copy_file(argv[1],later);
            Options task;
            task.operation=Operation::Split;
            task.inputs={first.wstring(),later.wstring()};
            task.output=work.wstring();task.batch_output=true;
            bool changed=false,monotonic=true,early=false;
            int last=0;
            auto result=execute(task,cancelled,[&](int done,int total,const std::wstring&){
                monotonic&=last<=done;last=done;
                if(done>=total/2&&!fs::exists(work/L"first_output_page_8.pdf"))early=true;
                if(!changed&&done>0){
                    fs::rename(later,work/L"previous.pdf");
                    fs::copy_file(first,later);
                    changed=true;
                }
            });
            require(changed&&monotonic&&!early,"Split progress reached completion before commit");
            require(result.succeeded==8&&result.failed==1&&!fs::exists(work/L"later_output_page_1.pdf"),
                    "Changed split source was not rejected");
            task.operation=Operation::Cut;
            task.inputs={first.wstring(),argv[3]};
            task.password=secret(L"known-secret");
            int asked=0;
            task.confirm_plaintext=[&](){++asked;return false;};
            auto denied=execute(task,cancelled);
            require(asked==1&&denied.cancelled&&denied.outputs.empty()&&!fs::exists(work/L"first_output.pdf"),
                    "Declined encryption change committed output");
            task.confirm_plaintext=[&](){++asked;return true;};
            auto allowed=execute(task,cancelled);
            require(asked==2&&allowed.succeeded==2&&allowed.output_encrypted==std::vector<bool>{false,false},
                    "Consent should be requested only once per task");
            task.operation=Operation::Split;task.inputs={first.wstring()};
            task.output_name=L"cancel.pdf";task.pages=L"1;2;3";
            auto partial=execute(task,cancelled,[&](int,int,const std::wstring&){
                if(fs::exists(work/L"cancel_part_1.pdf"))cancelled=true;
            });
            require(partial.cancelled&&partial.outputs.size()==1&&!fs::exists(work/L"cancel_part_2.pdf"),
                    "Partial split cancellation lost committed outputs");
            cancelled=false;
        }
        auto pump=[&](){auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(30);while(busy&&std::chrono::steady_clock::now()<limit){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}Sleep(5);}require(!busy,"Background task did not finish");};
        auto choose=[&](Operation op){TabCtrl_SetCurSel(controls[TAB],(int)op);NMHDR event{controls[TAB],TAB,TCN_SELCHANGE};SendMessageW(hwnd,WM_NOTIFY,TAB,(LPARAM)&event);};
        int checked_layouts=0;
        for(int lang:{1,2}){
          language=lang;apply_language();
        for(auto dimensions:std::vector<std::pair<int,int>>{{1060,850},{900,720},{800,720},{1920,1080}}){
          SetWindowPos(hwnd,nullptr,0,0,unit(dimensions.first),unit(dimensions.second),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
          std::vector<RECT> fixed_tabs;
          for(int t=0;t<operation_count;++t){RECT item;TabCtrl_GetItemRect(controls[TAB],t,&item);fixed_tabs.push_back(item);}
          for(int op=0;op<operation_count;++op){
            choose((Operation)op);
            require((int)options().operation==op,"Operation selection is not reflected in engine options");
            RECT client;GetClientRect(hwnd,&client);
            require(TabCtrl_GetItemCount(controls[TAB])==operation_count,"Missing function tabs");
            RECT tab_bounds;GetClientRect(controls[TAB],&tab_bounds);
            for(int t=0;t<operation_count;++t){RECT item;require(TabCtrl_GetItemRect(controls[TAB],t,&item),"Cannot read tab bounds");
                require(item.left>=0&&item.right<=tab_bounds.right&&item.top>=0&&item.bottom<=tab_bounds.bottom,"Function tab is clipped");
                require(EqualRect(&item,&fixed_tabs[t]),"Function tabs moved when changing the active tool");} 
            require((GetWindowLongPtrW(controls[TAB],GWL_STYLE)&TCS_BUTTONS)!=0,"Tools use rotating tab rows");
            require((GetWindowLongPtrW(controls[LIST],GWL_STYLE)&WS_HSCROLL)==0,"Empty list has a horizontal scrollbar");
            require((GetWindowLongPtrW(hwnd,GWL_STYLE)&WS_VSCROLL)==0,"Large window has an unnecessary vertical scrollbar");
            require(((GetWindowLongPtrW(controls[PASSWORD],GWL_STYLE)&WS_VISIBLE)!=0)==(op!=(int)Operation::Images),"Password shown for images");
            require(((GetWindowLongPtrW(controls[10001],GWL_STYLE)&WS_VISIBLE)!=0)==((field(L"pages").mask&mask((Operation)op))!=0),"Page selection hint shown for an unrelated tool");
            {}
            std::vector<RECT> rectangles;
            for(HWND item:widgets){
                if(!(GetWindowLongPtrW(item,GWL_STYLE)&WS_VISIBLE))continue;
                wchar_t classname[32];GetClassNameW(item,classname,32);
                if(wcscmp(classname,L"COMBOBOX")==0)continue; // Dropdown bounds include the popup list height.
                RECT bounds;GetWindowRect(item,&bounds);MapWindowPoints(nullptr,hwnd,(POINT*)&bounds,2);
                require(bounds.left>=0&&bounds.top>=0&&bounds.right<=client.right&&bounds.bottom<=client.bottom,"Visible control extends beyond client area");
                for(auto other:rectangles){RECT intersection;require(!IntersectRect(&intersection,&bounds,&other),"Visible controls overlap");}
                rectangles.push_back(bounds);
            }
            ++checked_layouts;
          }
        }
        }
        language=1;apply_language();
        UINT actual_dpi=dpi;
        for(UINT scale:{144u,192u}){
            dpi=scale;refresh_font();SetWindowPos(hwnd,nullptr,0,0,unit(1060),unit(850),SWP_NOMOVE|SWP_NOZORDER);choose(Operation::Watermark);layout();
            RECT client;GetClientRect(hwnd,&client);RECT run;GetWindowRect(controls[RUN],&run);MapWindowPoints(nullptr,hwnd,(POINT*)&run,2);
            require(run.bottom<=client.bottom,"Start button clipped in DPI-scaled initial window");
            SetWindowPos(hwnd,nullptr,0,0,unit(900),unit(500),SWP_NOMOVE|SWP_NOZORDER);layout();require(scroll_range>0,"Small screen did not expose vertical scrolling");
            SendMessageW(hwnd,WM_VSCROLL,SB_BOTTOM,0);GetWindowRect(controls[RUN],&run);MapWindowPoints(nullptr,hwnd,(POINT*)&run,2);GetClientRect(hwnd,&client);
            require(run.top>=0&&run.bottom<=client.bottom,"Start button not reachable after scrolling");
            SendMessageW(hwnd,WM_VSCROLL,SB_TOP,0);
        }
        dpi=actual_dpi;refresh_font();SetWindowPos(hwnd,nullptr,0,0,unit(1060),unit(850),SWP_NOMOVE|SWP_NOZORDER);layout();
        require(!IsWindowEnabled(controls[REMOVE])&&!IsWindowEnabled(controls[CLEAR])&&!IsWindowEnabled(controls[UP])&&!IsWindowEnabled(controls[DOWN]),"Empty-list actions enabled");
        require(!IsWindowEnabled(controls[OPENOUTPUT]),"Output-folder button enabled before a result exists");
        for(auto mode:{Operation::Cut,Operation::Nup,Operation::Booklet}){
            choose(mode);
            require(!options().strict_crop,"Strict crop must be opt-in");
            auto toggle=field(L"strict").edit;
            SendMessageW(toggle,BM_CLICK,0,0);
            require(options().strict_crop&&!IsWindowEnabled(field(L"preserve").edit),"Strict crop binding failed");
            if(mode==Operation::Cut){
                require(IsWindowEnabled(field(L"half").edit),"Strict export choice disabled");
                SendMessageW(field(L"half").edit,CB_SETCURSEL,2,0);
                require(options().cut_half==2,"Strict half missing");
                require(get(L"half")==tr(L"仅右半页（仅选中页）"),"Physical export side missing");
                SendMessageW(field(L"cutorder").edit,CB_SETCURSEL,1,0);layout();
                require(get(L"half")==tr(L"仅左半页（仅选中页）"),"Physical export side wrong after reversing");
            }
            choose(Operation::Rotate);
            require(!options().strict_crop&&!options().cut_half,"Strict crop leaked to rotate");
            choose(mode);
            require(options().strict_crop,"Strict mode lost on tab switch");
            SendMessageW(toggle,BM_CLICK,0,0);
            require(!options().strict_crop&&!options().cut_half,"Visual mode must export both halves");
        }
        choose(Operation::Cut);SendMessageW(field(L"cutaxis").edit,CB_SETCURSEL,1,0);layout();
        SendMessageW(field(L"cutorder").edit,CB_SETCURSEL,1,0);
        require(options().cut_horizontal&&options().cut_reverse,"Cut direction/order not connected");
        choose(Operation::Rotate);choose(Operation::Cut);
        require(options().cut_horizontal&&options().cut_reverse,"Cut options lost on tab switch");
        choose(Operation::Rotate);
        SetWindowTextW(field(L"pages").edit,L"2-7");
        choose(Operation::Delete);require(get(L"pages").empty(),"Different tools share a page selection unexpectedly");
        choose(Operation::Rotate);require(get(L"pages")==L"2-7","Tab switch lost page selection");
        choose(Operation::Images);SendMessageW(field(L"paper").edit,CB_SETCURSEL,1,0);
        choose(Operation::Booklet);require(selected(L"paper")==0&&get(L"margin")==L"0","Booklet default is not landscape/full A4");
        choose(Operation::Rotate);
        SetWindowTextW(field(L"opacity").edit,L"invalid hidden value");
        require(!IsWindowEnabled(controls[RUN]),"Start enabled with empty list");
        add_paths({argv[1],argv[1]});
        require(inputs().size()==1,"Duplicate inputs not removed");
        auto source=std::filesystem::path(argv[1]);auto expected=source.parent_path()/(source.stem().wstring()+L"_output.pdf");
        require(text(controls[OUTPUT])==expected.wstring(),"Default output full path missing after file selection");
        SetWindowTextW(controls[OUTPUT],argv[2]);choose(Operation::Extract);choose(Operation::Rotate);
        require(text(controls[OUTPUT])==argv[2],"Tab switch lost manual output edit");
        auto prior_inputs=inputs();auto prior_pages=get(L"pages");
        SendMessageW(field(L"parity").edit,CB_SETCURSEL,2,0);
        for(int lang:{2,1,0,1}){
            language=lang;apply_language();
            require(inputs()==prior_inputs&&get(L"pages")==prior_pages&&selected(L"parity")==2,"Language switch lost files or parameter values");
            require(text(controls[OUTPUT])==argv[2],"Language switch changed manual output");
            require(text(controls[LANGUAGE])==L"Languages","Language menu caption changed with the selected language");
            require(text(controls[ADD])==(english()?L"Add files...":L"添加文件…"),"Language switch did not translate buttons");
            require(english()==(lang==2||(lang==0&&PRIMARYLANGID(GetUserDefaultUILanguage())!=LANG_CHINESE)),"System language was not followed");
            for(auto& entry:translations){require(wcscmp(tr(entry.zh),english()?entry.en:entry.zh)==0,"Missing translation");}
        }

        displayed_result=Result{};
        displayed_result->outputs={L"C:\\用户\\输出文件.pdf"};
        displayed_result->warnings={L"页面选择：删除 2 页，保留 6 页。"};
        displayed_result->errors={L"原文件.pdf：没有符合条件的页面，请检查页码范围和起始页"};
        language=2;apply_language();
        require(text(controls[LOG]).find(L"Selection: delete 2 pages; keep 6 pages.")!=std::wstring::npos,"Result counts were not translated");
        require(text(controls[LOG]).find(L"No pages match.")!=std::wstring::npos,"Error message was not translated");
        require(text(controls[LOG]).find(displayed_result->outputs[0])!=std::wstring::npos,"Language switch translated a user output path");
        language=1;apply_language();displayed_result.reset();
        auto folder=std::filesystem::path(argv[2]).parent_path()/L"ui-folder";std::filesystem::create_directory(folder);
        std::filesystem::copy_file(argv[1],folder/L"doc10.pdf");std::filesystem::copy_file(argv[1],folder/L"doc2.pdf");
        add_paths({folder.wstring()});require(busy,"Folder scan did not run in background");pump();auto list=inputs();require(list.size()==3,"Folder not expanded into file list");
        require(std::filesystem::path(list[1]).filename()==L"doc2.pdf"&&std::filesystem::path(list[2]).filename()==L"doc10.pdf","Folder order is not natural");
        SendMessageW(controls[LIST],LB_SETSEL,TRUE,1);SendMessageW(controls[LIST],LB_SETSEL,TRUE,2);
        SendMessageW(hwnd,WM_COMMAND,MAKEWPARAM(LIST,LBN_SELCHANGE),0);
        require(IsWindowEnabled(controls[REMOVE])&&IsWindowEnabled(controls[UP])&&!IsWindowEnabled(controls[DOWN]),"Selection actions do not reflect list boundaries");
        SendMessageW(hwnd,WM_COMMAND,UP,0);auto reordered=inputs();
        require(reordered==std::vector<std::wstring>{list[1],list[2],list[0]},"Moving a selected block changed relative order");
        require(selected_files()==std::vector<int>{0,1},"Selection lost when moving a block");
        SendMessageW(hwnd,WM_COMMAND,DOWN,0);require(inputs()==list,"Moving a block down did not restore order");
        SendMessageW(controls[LIST],WM_KEYDOWN,VK_DELETE,0);require(inputs()==std::vector<std::wstring>{list[0]},"Delete key did not remove all selected entries");
        require(std::filesystem::exists(list[1])&&std::filesystem::exists(list[2]),"Removing list entries deleted input files");
        append_paths({list[1],list[2]});
        SetWindowTextW(controls[OUTPUT],L"");update_output_preview();
        require(text(controls[OUTPUT]).find(L"output")!=std::wstring::npos,"Batch default does not use output subdirectory");
        require(options().output_name==L"{name}_output.pdf","Batch output name template missing");
        SetWindowTextW(controls[OUTPUT],(folder/L"custom"/L"{name}.pdf").c_str());
        require(options().output==(folder/L"custom").wstring(),"Manual batch output directory not preserved");
        for(int command:{REMOVE,CLEAR}){
            SendMessageW(controls[LIST],LB_SETSEL,TRUE,-1);SendMessageW(hwnd,WM_COMMAND,command,0);
            require(inputs().empty(),"Empty list retained folder batch state");
            SetWindowTextW(controls[OUTPUT],L"");add_paths({argv[1]});
            require(text(controls[OUTPUT])==expected.wstring(),"Single file did not return to original-directory output");
        }
        SendMessageW(controls[LIST],LB_SETSEL,TRUE,-1);SendMessageW(controls[LIST],WM_KEYDOWN,VK_DELETE,0);
        require(inputs().empty(),"Delete did not empty the list");add_paths({argv[1]});
        SetWindowTextW(controls[OUTPUT],argv[2]);
        SendMessageW(field(L"parity").edit,CB_SETCURSEL,1,0);SetWindowTextW(field(L"pages").edit,L"2-7");
        auto opt=options();require(opt.parity==Parity::Odd&&opt.pages==L"2-7","Range/parity GUI options not connected");
        int queued=0;while(queued<20000&&PostMessageW(hwnd,WM_NULL,0,0))++queued;
        require(queued>0&&queued<20000,"Could not exercise a full message queue");
        start();require(busy,"Native start did not enter busy state");require(IsWindowEnabled(controls[CANCEL]),"Cancel not enabled");
        require(!IsWindowEnabled(controls[TAB]),"Editing still enabled while task runs");
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        while(busy&&std::chrono::steady_clock::now()<deadline){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}Sleep(5);}
        require(!busy,"Worker did not complete");require(!worker.joinable(),"Worker not joined after completion");
        require(std::filesystem::exists(argv[2]),"Native UI did not produce output");
        require(text(controls[LOG]).find(L"成功 1")!=std::wstring::npos,"GUI summary not updated");
        require(IsWindowEnabled(controls[OPENOUTPUT])&&last_output==argv[2],"Completed output cannot be located");
        require(IsWindowEnabled(controls[RUN])&&!IsWindowEnabled(controls[CANCEL]),"GUI busy state not restored");
        SetWindowTextW(controls[OUTPUT],(std::wstring(argv[2])+L".cancelled.pdf").c_str());start();
        SendMessageW(hwnd,WM_CLOSE,0,0);
        while(IsWindow(hwnd)&&std::chrono::steady_clock::now()<deadline){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}Sleep(5);}
        require(!IsWindow(hwnd)&&!worker.joinable(),"Close while busy did not cancel/join safely");
        CoUninitialize();std::cout<<"PASS: "<<checked_layouts<<" layouts, range/parity binding, hidden-field isolation, async execute, completion, worker join, safe busy close\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';if(worker.joinable()){cancelled=true;worker.join();}return 1;}
}

