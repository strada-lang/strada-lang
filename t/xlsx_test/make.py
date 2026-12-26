# files by xlsxwriter and openpyxl; the expected dump is openpyxl's reading
import xlsxwriter,openpyxl,datetime,random,sys,re
d=sys.argv[1]; random.seed(4)
fm=["General","0.00","#,##0;[Red]-#,##0","yyyy-mm-dd","d/m/yy","dd.mm.yyyy hh:mm","h:mm AM/PM","[h]:mm:ss","mm:ss","mmm yyyy",'0" days"','"day "0','0\\d','[$-409]d mmm yyyy;@','[$€-407] #,##0.00','_-* #,##0.00_-','hh:mm:ss.000','[Blue]0','0.0"s"','yyyy"y";0','@','0.00E+00','[mm]:ss','dddd','0;"d";0']
def fill(wb):
    n=0
    ws=wb.add_worksheet("One"); f=[wb.add_format({"num_format":x}) for x in fm]; b=wb.add_format({"bold":1})
    for i,x in enumerate(fm):
        ws.write_string(i,0,x)
        for j,v in enumerate([0,0.25,1,59,61.5,43831.75,12345.678,-3.5]): ws.write_number(i,j+1,v,f[i])
    w2=wb.add_worksheet("Z\u00fcrich & <Co>");
    w2.write_rich_string("B2","plain ",b,"bold é"," _x0041_ end"); w2.write_boolean("C2",True); w2.write_formula("D2","=1/0",None,"#DIV/0!"); w2.write_formula("E2","=\"a\"&\"<b>\"",None,"a<b>"); w2.write_formula("F2","=B9*2",None,4.5)
    w2.write_string("A5","x\ny\t z "); w2.write_blank("B5",None,b); w2.merge_range("C7:E8","merged",b); w2.write_url("A10","https://example.com/?a=1&b=2",None,"link & text"); w2.write_array_formula("A12:A13","{=ROW(A1:A2)}",None,1)
    w3=wb.add_worksheet("empty"); w4=wb.add_worksheet("hidden"); w4.hide(); w4.write(1048575,16383,"corner")
# x1..x3 by xlsxwriter, x4 by openpyxl
for name,o in (("x1",{}),("x2",{"constant_memory":True}),("x3",{"default_date_format":"yyyy","date_1904":True})):
    wb=xlsxwriter.Workbook(f"{d}/{name}.xlsx",o); fill(wb); wb.close()
wb=openpyxl.Workbook(); ws=wb.active; ws.title="op"; ws.append([1,2.5,"a & b",True,datetime.datetime(2020,2,29,12,30,15),datetime.date(1999,12,31),datetime.time(23,59,59),datetime.timedelta(hours=30,minutes=5),None,"=A1+1","  sp  "]); ws.merge_cells("A3:B4"); ws["A3"]="é😀"; wb.save(f"{d}/x4.xlsx")
