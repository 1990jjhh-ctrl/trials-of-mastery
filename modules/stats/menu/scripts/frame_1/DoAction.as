// The stat menu's display and input (ST-21, ST-24). It shows pages of text and
// buttons and knows no stats; the plugin decides what a press does.
//
// The plugin calls:
//   FitPages(page, page, ...)  sets the panel's size for all pages of one
//                              overview or of one list, so that it stays the
//                              same from page to page. Comes before ShowPage().
//   ShowPage(focus, page)      shows a page in place of the last one, with the
//                              highlight on the button with the index focus.
//
// Each page is a run of arguments:
//   kind         "overview" or "list"
//   heading      or "" for none
//   line count, button count
//   name, rest   for each line: the text of an overview, or the one line on
//                top of a list ("Free points", ": 3")
//   text, name, rest
//                for each button: its text, and what a list shows next to it
//                ("CHA", "Charisma", ": 12"); "" for nothing
// Where a name and its rest are too wide together, the name loses its end.
//
// The plugin gets, through its FxDelegate:
//   press(index)  a button was pressed. Every press is reported, also one right
//                 after a page change; the plugin ignores those.
//   cancel()      Escape, Tab or the gamepad's B.

_global.gfxExtensions = true;

var STAGE_WIDTH = 1280;
var STAGE_HEIGHT = 720;
var MARGIN = 28;
var TEXT_SIZE = 22;
var HEADING_SIZE = 28;
var ROW_HEIGHT = 36;
var HEADING_HEIGHT = 52;
// The panel follows its content between these. The smallest widths suit the
// usual texts, the largest height is that of 20 lines or 15 buttons.
var LIMITS = {
	overview: {minWidth: 900, maxWidth: 1100, minHeight: 300, maxHeight: 672},
	list: {minWidth: 640, maxWidth: 900, minHeight: 252, maxHeight: 672}
};
var BUTTON_WIDTH = 190;
var CAPTION_INDENT = 12;
// From a button's or a row's top to its text.
var CAPTION_TOP = 3;
// Where the text next to the buttons starts in the panel.
var TEXT_X = MARGIN + BUTTON_WIDTH + MARGIN;

var CAPTION_ALPHA = 65;
var HIGHLIGHT_ALPHA = 22;
var LINE_ALPHA = 40;
var BORDER_ALPHA = 55;
var BORDER_WIDTH = 2;
var PANEL_ALPHA = 85;

var KEY_CANCEL = 9;
var KEY_ACCEPT = 13;
var KEY_ESCAPE = 27;
var KEY_UP = 38;
var KEY_DOWN = 40;

var panelSize = undefined;
var pageClip = undefined;
var buttons = new Array();
var focused = -1;
// The button under the mouse, or -1. The mouse moves the highlight only when it
// moves itself: a button that a new page puts under a resting mouse rolls over
// too, and would take the highlight from the button that the plugin chose.
var hovered = -1;
var mouseAtPage = undefined;
var mouseAtMove = undefined;

// FxDelegate takes the first argument as the ID of an answer, which nobody
// waits for.
function notify(event, value)
{
	flash.external.ExternalInterface.call(event, 0, value);
}

function box(parent, kind, x, y, width, height, alpha)
{
	var depth = parent.getNextHighestDepth();
	var clip = parent.attachMovie(kind, "box" + depth, depth);
	clip._x = x;
	clip._y = y;
	clip._width = width;
	clip._height = height;
	clip._alpha = alpha;
	return clip;
}

function label(parent, text, size, x, y)
{
	var depth = parent.getNextHighestDepth();
	var clip = parent.attachMovie("Label", "label" + depth, depth);
	var field = clip.field;
	clip._x = x;
	clip._y = y;
	field.noTranslate = true;
	field.autoSize = "left";
	var format = field.getNewTextFormat();
	format.size = size;
	field.setNewTextFormat(format);
	field.text = text;
	return clip;
}

function measure(text, size)
{
	var probe = label(_root, text, size, 0, 0);
	var measured = {width: probe.field._width, height: probe.field._height};
	probe.removeMovieClip();
	return measured;
}

// A name and its rest as one text. The name loses its end where the two are
// wider than width.
function shorten(name, rest, size, width)
{
	var shown = name + rest;
	var probe = label(_root, shown, size, 0, 0);
	for (var end = name.length - 1; end >= 0 && probe.field._width > width; end--)
	{
		shown = name.substring(0, end) + "..." + rest;
		probe.field.text = shown;
	}
	probe.removeMovieClip();
	return shown;
}

function setFocus(index)
{
	if (index == focused || index < 0 || index >= buttons.length)
	{
		return;
	}
	if (focused >= 0)
	{
		buttons[focused].highlight._alpha = 0;
		buttons[focused].caption._alpha = CAPTION_ALPHA;
	}
	focused = index;
	buttons[index].highlight._alpha = HIGHLIGHT_ALPHA;
	buttons[index].caption._alpha = 100;
}

function mousePosition()
{
	return _root._xmouse + " " + _root._ymouse;
}

function addButton(text, x, y)
{
	var depth = pageClip.getNextHighestDepth();
	var clip = pageClip.createEmptyMovieClip("button" + depth, depth);
	var caption = shorten(text, "", TEXT_SIZE, BUTTON_WIDTH - 2 * CAPTION_INDENT);
	clip._x = x;
	clip._y = y;
	clip.index = buttons.length;
	// The highlight is also the area that reacts to the mouse.
	clip.highlight = box(clip, "Light", 0, 0, BUTTON_WIDTH, ROW_HEIGHT, 0);
	clip.caption = label(clip, caption, TEXT_SIZE, CAPTION_INDENT, CAPTION_TOP);
	clip.caption._alpha = CAPTION_ALPHA;
	clip.tabEnabled = false;
	clip.focusEnabled = false;
	clip._focusrect = false;
	clip.onRollOver = function()
	{
		hovered = this.index;
		if (mousePosition() != mouseAtPage)
		{
			setFocus(hovered);
		}
	};
	clip.onRollOut = function()
	{
		hovered = -1;
	};
	clip.onPress = function()
	{
		setFocus(this.index);
		notify("press", this.index);
	};
	buttons.push(clip);
}

// Draws the empty panel in the middle of the stage and returns its corner.
function addPanel(width, height)
{
	var x = Math.round((STAGE_WIDTH - width) / 2);
	var y = Math.round((STAGE_HEIGHT - height) / 2);
	box(pageClip, "Dark", x, y, width, height, PANEL_ALPHA);
	box(pageClip, "Light", x, y, width, BORDER_WIDTH, BORDER_ALPHA);
	box(pageClip, "Light", x, y + height - BORDER_WIDTH, width, BORDER_WIDTH, BORDER_ALPHA);
	box(pageClip, "Light", x, y, BORDER_WIDTH, height, BORDER_ALPHA);
	box(pageClip, "Light", x + width - BORDER_WIDTH, y, BORDER_WIDTH, height, BORDER_ALPHA);
	return {x: x, y: y};
}

// Reads the page that starts at args[at]; its end is where the next one starts.
function readPage(args, at)
{
	var page = {kind: args[at], heading: args[at + 1], lines: new Array(), buttons: new Array()};
	var linesEnd = at + 4 + 2 * args[at + 2];
	page.end = linesEnd + 3 * args[at + 3];
	for (var i = at + 4; i < linesEnd; i += 2)
	{
		page.lines.push({name: args[i], rest: args[i + 1]});
	}
	for (var j = linesEnd; j < page.end; j += 3)
	{
		page.buttons.push({text: args[j], name: args[j + 1], rest: args[j + 2]});
	}
	return page;
}

// The size of the panel that shows the whole page.
function contentSize(page)
{
	var isList = page.kind == "list";
	var texts = isList ? page.buttons : page.lines;
	var joined = new Array();
	for (var i = 0; i < texts.length; i++)
	{
		joined.push(texts[i].name + texts[i].rest);
	}
	var text = measure(joined.join("\n"), TEXT_SIZE);
	var width = TEXT_X + text.width + MARGIN;
	var height = Math.max(text.height, page.buttons.length * ROW_HEIGHT) + 2 * MARGIN;
	if (isList)
	{
		var top = measure(page.lines[0].name + page.lines[0].rest, HEADING_SIZE).width;
		if (page.heading.length > 0)
		{
			top += measure(page.heading, HEADING_SIZE).width + MARGIN;
		}
		width = Math.max(width, top + 2 * MARGIN);
	}
	if (isList || page.heading.length > 0)
	{
		height += HEADING_HEIGHT;
	}
	return {width: Math.ceil(width), height: Math.ceil(height)};
}

function FitPages()
{
	var limits = LIMITS[arguments[0]];
	var width = limits.minWidth;
	var height = limits.minHeight;
	for (var at = 0; at < arguments.length; at = page.end)
	{
		var page = readPage(arguments, at);
		var content = contentSize(page);
		width = Math.max(width, content.width);
		height = Math.max(height, content.height);
	}
	panelSize = {width: Math.min(limits.maxWidth, width), height: Math.min(limits.maxHeight, height)};
}

// The buttons on the left, the heading and the text on the right. Without a
// heading, both columns start at the top.
function showOverview(page)
{
	var corner = addPanel(panelSize.width, panelSize.height);
	var top = corner.y + MARGIN;
	box(pageClip, "Light", corner.x + TEXT_X - MARGIN / 2, top, 1, panelSize.height - 2 * MARGIN, LINE_ALPHA);
	if (page.heading.length > 0)
	{
		label(pageClip, page.heading, HEADING_SIZE, corner.x + TEXT_X, top - 4);
		top += HEADING_HEIGHT;
	}
	var lines = new Array();
	for (var line = 0; line < page.lines.length; line++)
	{
		lines.push(shorten(page.lines[line].name, page.lines[line].rest, TEXT_SIZE, panelSize.width - TEXT_X - MARGIN));
	}
	label(pageClip, lines.join("\n"), TEXT_SIZE, corner.x + TEXT_X, top);
	for (var i = 0; i < page.buttons.length; i++)
	{
		addButton(page.buttons[i].text, corner.x + MARGIN, top + i * ROW_HEIGHT);
	}
}

// The line on top of a list: on the left, or on the right of a heading.
function addListTop(page, x, y, width)
{
	var line = page.lines[0].name + page.lines[0].rest;
	if (page.heading.length == 0)
	{
		label(pageClip, line, HEADING_SIZE, x, y);
		return;
	}
	var lineWidth = measure(line, HEADING_SIZE).width;
	label(pageClip, shorten(page.heading, "", HEADING_SIZE, width - lineWidth - MARGIN), HEADING_SIZE, x, y);
	label(pageClip, line, HEADING_SIZE, x + width - lineWidth, y);
}

// One row per button, with its name and rest next to it.
function showList(page)
{
	var corner = addPanel(panelSize.width, panelSize.height);
	var x = corner.x + MARGIN;
	var top = corner.y + MARGIN;
	var width = panelSize.width - 2 * MARGIN;
	addListTop(page, x, top - 4, width);
	box(pageClip, "Light", x, top + HEADING_HEIGHT - 10, width, 1, LINE_ALPHA);
	for (var i = 0; i < page.buttons.length; i++)
	{
		var button = page.buttons[i];
		var y = top + HEADING_HEIGHT + i * ROW_HEIGHT;
		var text = shorten(button.name, button.rest, TEXT_SIZE, panelSize.width - TEXT_X - MARGIN);
		addButton(button.text, x, y);
		label(pageClip, text, TEXT_SIZE, corner.x + TEXT_X, y + CAPTION_TOP);
	}
}

function ShowPage(focus)
{
	var page = readPage(arguments, 1);
	if (pageClip != undefined)
	{
		pageClip.removeMovieClip();
	}
	pageClip = _root.createEmptyMovieClip("page", 1);
	buttons = new Array();
	focused = -1;
	hovered = -1;
	mouseAtPage = mousePosition();
	mouseAtMove = mouseAtPage;
	if (page.kind == "list")
	{
		showList(page);
	}
	else
	{
		showOverview(page);
	}
	setFocus(focus);
}

var keys = new Object();
keys.onKeyDown = function()
{
	var code = Key.getCode();
	if (code == KEY_UP)
	{
		setFocus((focused + buttons.length - 1) % buttons.length);
	}
	else if (code == KEY_DOWN)
	{
		setFocus((focused + 1) % buttons.length);
	}
	else if (code == KEY_ACCEPT)
	{
		notify("press", focused);
	}
	else if (code == KEY_CANCEL || code == KEY_ESCAPE)
	{
		notify("cancel");
	}
};
Key.addListener(keys);

// For a mouse that moves within the button it rested on.
var mouse = new Object();
mouse.onMouseMove = function()
{
	if (mousePosition() != mouseAtMove)
	{
		mouseAtMove = mousePosition();
		setFocus(hovered);
	}
};
Mouse.addListener(mouse);
_root._focusrect = false;
