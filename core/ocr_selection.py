"""Independent source-image text ranges from actual OCR polygons.

Native mechanism and limitations: docs/research/ocr-image-selection.md.
No character boxes are estimated from the width of a multi-character word.
"""
from dataclasses import dataclass
import math
import unicodedata
from PySide6.QtCore import QPointF,QRectF,Qt
from PySide6.QtGui import QPainterPath,QPolygonF,QTransform


@dataclass(frozen=True)
class SelectionUnit:
    start: int
    end: int
    row: int
    polygon: QPolygonF


def _polygon(item):
    points=item.polygon or ((item.rect.x,item.rect.y),(item.rect.right,item.rect.y),
                           (item.rect.right,item.rect.bottom),(item.rect.x,item.rect.bottom))
    return QPolygonF([QPointF(x,y) for x,y in points])


class OcrSelectionData:
    def __init__(self,result=None):
        self.text=''
        self.units=[]
        self.transforms={}
        self.rows={}
        self.row_units={}
        for row,line in enumerate(result.lines if result is not None else ()):
            if not line.text:
                continue
            if self.text:
                self.text+='\n'
            start=len(self.text)
            self.text+=line.text
            self.rows[row]=(start,line.text)
            self.row_units[row]=[]
            outline=_polygon(line)
            origin=outline[0]
            across,down=outline[1]-origin,outline[-1]-origin
            width,height=math.hypot(across.x(),across.y()),math.hypot(down.x(),down.y())
            self.transforms[row]=(QTransform(across.x()/width,across.y()/width,
                down.x()/height,down.y()/height,origin.x(),origin.y()) if width and height else QTransform())
            offset=0
            # A fallback word is one selectable range, never guessed glyphs.
            for word in line.words or (line,):
                position=line.text.find(word.text,offset) if word.text else -1
                if position<0:
                    continue
                end=position+len(word.text)
                self.row_units[row].append(len(self.units))
                self.units.append(SelectionUnit(start+position,start+end,row,_polygon(word)))
                offset=end

    def character_at(self,point,nearest=False):
        closest=-1
        distance=math.inf
        for index,unit in enumerate(self.units):
            if unit.polygon.containsPoint(point,Qt.FillRule.OddEvenFill):
                return index
            if nearest:
                rect=unit.polygon.boundingRect()
                dx=max(rect.left()-point.x(),0,point.x()-rect.right())
                dy=max(rect.top()-point.y(),0,point.y()-rect.bottom())
                candidate=dx*dx+dy*dy
                if candidate<distance:
                    closest,distance=index,candidate
        return closest

    def selected_text(self,first,last):
        if not (0<=first<len(self.units) and 0<=last<len(self.units)):
            return ''
        low,high=sorted((first,last))
        return self.text[self.units[low].start:self.units[high].end]

    def highlights(self,query,layout=0,remove_spaces=False):
        query=query.replace('\u2028','\n').replace('\u2029','\n').replace('\r\n','\n').replace('\r','\n')
        query=unicodedata.normalize('NFKC',query)
        if remove_spaces:
            query=''.join(char for char in query if not char.isspace() or char in '\r\n')
        if not query:
            return ()
        matched=set()
        # Rows are the only trustworthy groups from the current local backend.
        # Do not guess semantic TextBlock membership for cross-row matching.
        for row,(offset,text) in self.rows.items():
            unit_at={position:index for index in self.row_units[row]
                     for position in range(self.units[index].start,self.units[index].end)}
            indices=[];normalized=[]
            low=len(text)-len(text.lstrip()) if layout==0 else 0
            high=len(text.rstrip()) if layout==0 else len(text)
            for position in range(low,high):
                for char in unicodedata.normalize('NFKC',text[position]):
                    if remove_spaces and char.isspace() and char not in '\r\n':
                        continue
                    normalized.append(char)
                    indices.append(unit_at.get(offset+position,-1))
            source=''.join(normalized)
            position=source.find(query)
            while position>=0:
                matched.update(index for index in indices[position:position+len(query)] if index>=0)
                position=source.find(query,position+len(query))
        return tuple(sorted(matched))

    def path(self,indices):
        """Continuous bands for adjacent units in the same source row frame."""
        path=QPainterPath()
        span=[]
        def flush():
            if not span:
                return
            transform=self.transforms[self.units[span[0]].row]
            inverse,invertible=transform.inverted()
            if not invertible:
                for index in span:
                    path.addPolygon(self.units[index].polygon)
                return
            rect=QRectF()
            for index in span:
                bounds=inverse.map(self.units[index].polygon).boundingRect()
                rect=bounds if rect.isNull() else rect.united(bounds)
            band=QPainterPath();band.addRect(rect)
            path.addPath(transform.map(band))
        for index in sorted(set(indices)):
            if not 0<=index<len(self.units):
                continue
            if span and (index!=span[-1]+1 or self.units[index].row!=self.units[span[-1]].row):
                flush();span=[]
            span.append(index)
        flush()
        return path
