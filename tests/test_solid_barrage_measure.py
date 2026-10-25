"""UART fragmentation and retry selection regression."""
import importlib.util
from pathlib import Path
import unittest

spec=importlib.util.spec_from_file_location('measure_solid',Path(__file__).resolve().parents[1]/'scripts/measure_solid_barrage.py')
measure=importlib.util.module_from_spec(spec)
spec.loader.exec_module(measure)

def record(kind,size=1,n=7,sw=0,miss=0,hi=0):
    fields=dict(size=size,n=n,sw=sw,repeat=1,frames=60,elapsed_hi=hi,
                elapsed_lo=100000000,work=1000000,peak=1000001,eng=0 if sw else 500000,
                miss=miss,cmds=0 if sw else n+1,hash_begin=123,hash_end=456,uf=0,axi=0)
    return 'SOLID '+kind+''.join(f' {k}={v:08x}' for k,v in fields.items())+'\r\n'

class ParserTest(unittest.TestCase):
    def test_every_fragment_boundary(self):
        line=record('hardware')
        for cut in range(len(line)-1):
            self.assertEqual(measure.parse(line[:cut]),[])
        self.assertEqual(len(measure.parse(line)),1)
    def test_elapsed_64bit(self):
        row,=measure.parse(record('cpu',sw=1,hi=1))
        self.assertEqual(row['elapsed_seconds'],(2**32+100000000)/1e8)
    def test_rejected_pair_before_selected_pair(self):
        text=''
        for size in [1,2,4,8,16]:
            for n,miss in [(8,1),(7,0)]:
                text+=record('probe',size,n,miss=miss)
                text+=record('hardware',size,n,miss=miss)
                text+=record('cpu',size,n,sw=1)
                text+=record('hardware_after',size,n,miss=miss)
                text+=f'SOLID audit size={size:08x} n={n:08x} bad=00000000\r\n'
            text+=f'SOLID selected size={size:08x} n=00000007 bad=00000000\r\n'
        rows=measure.summarize(measure.parse(text))
        self.assertEqual([r['max_n'] for r in rows],[7]*5)
        self.assertTrue(all(r['adjacent_failures']==1 for r in rows))

if __name__=='__main__':unittest.main()
