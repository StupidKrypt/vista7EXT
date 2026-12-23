"""mkcfg.py <app copy> <record folder, Windows path> <sources: comma list of color,text,monitor,window,browser>
a portable OBS configuration with one scene, no first-run wizard; recording MKV with x264 in software"""
import sys,os,json,uuid,shutil
A,rec,want=sys.argv[1],sys.argv[2],sys.argv[3].split(',')
C=A+'/config/obs-studio'; shutil.rmtree(A+'/config',ignore_errors=True); os.makedirs(C+'/basic/scenes'); os.makedirs(C+'/basic/profiles/Untitled')
rec=rec.replace('\\','\\\\')
open(C+'/user.ini','w').write('\ufeff[General]\nFirstRun=true\nConfirmOnExit=false\n\n[Basic]\nProfile=Untitled\nProfileDir=Untitled\nSceneCollection=Untitled\nSceneCollectionFile=Untitled.json\nConfigOnNewProfile=false\n')
open(C+'/global.ini','w').write('\ufeff[General]\nPre31Migrated=true\nInfoIncrement=999\n')
open(C+'/basic/profiles/Untitled/basic.ini','w').write('\ufeff[General]\nName=Untitled\n\n[Output]\nMode=Simple\nFilenameFormatting=test\nOverwriteIfExists=true\n\n[SimpleOutput]\nFilePath=%s\nRecFormat2=mkv\nVBitrate=2500\nStreamEncoder=x264\nRecQuality=Stream\nPreset=ultrafast\n\n[Video]\nBaseCX=1280\nBaseCY=720\nOutputCX=1280\nOutputCY=720\nFPSCommon=30\nColorFormat=NV12\n'%rec)
S={'color':('color_source_v3',{'color':0xFF2040E0,'width':320,'height':180},0,0),          # ABGR: red E0, green 40, blue 20
   'text':('text_gdiplus_v3',{'text':'VistaExt','font':{'face':'Arial','size':96,'style':'Regular','flags':0}},340,20),
   'monitor':('monitor_capture',{'monitor_id':'\\\\.\\DISPLAY1','monitor':0,'method':0},0,200),
   'window':('window_capture',{'window':'VxChrome:Chrome_WidgetWin_1:chromewin.exe','method':0},700,0),
   'browser':('browser_source',{'url':'data:text/html,<body style="background:%23208040;color:white;font:40px Arial">Browser source</body>','width':400,'height':200},860,500)}
src=[];items=[]
for i,k in enumerate(want):
    id_,st,x,y=S[k]; u=str(uuid.uuid4())
    src.append({'name':k,'uuid':u,'id':id_.rsplit('_v',1)[0],'versioned_id':id_,'settings':st,'mixers':0,'enabled':True,'muted':False,'volume':1.0})
    items.append({'name':k,'source_uuid':u,'visible':True,'locked':False,'rot':0.0,'pos':{'x':float(x),'y':float(y)},'scale':{'x':0.5,'y':0.5} if k=='monitor' else {'x':1.0,'y':1.0},'align':5,'bounds_type':0,'bounds_align':0,'bounds':{'x':0.0,'y':0.0},'id':i+1})
src.append({'name':'Scene','uuid':str(uuid.uuid4()),'id':'scene','versioned_id':'scene','settings':{'id_counter':len(items),'custom_size':False,'items':items},'mixers':0,'enabled':True,'canvas_uuid':'6c69626f-6273-4c00-9d88-c5136d61696e'})
json.dump({'name':'Untitled','sources':src,'groups':[],'scene_order':[{'name':'Scene'}],'current_scene':'Scene','current_program_scene':'Scene','current_transition':'Fade','transition_duration':300,'transitions':[],'version':2},open(C+'/basic/scenes/Untitled.json','w'),indent=1)
