"""Set a board's title block.  python3 /work/tools/set_title_block.py <board> <title> <rev> <date> <company> [comment...]"""
import sys

import pcbnew

path, title, rev, date, company, *comments = sys.argv[1:]
b = pcbnew.LoadBoard(path)
tb = b.GetTitleBlock()
tb.SetTitle(title); tb.SetRevision(rev); tb.SetDate(date); tb.SetCompany(company)
for i, c in enumerate(comments):
    tb.SetComment(i, c)
b.Save(path)
print("title block:", title, rev)
